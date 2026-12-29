#include "podcast_player.h"
#include "noc_outbox.h"
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define C "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define D "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define REF "1111111111111111111111111111111111111111111111111111111111111111"

static void sql(RFStore *db, const char *query)
{
  assert(sqlite3_exec(db->db, query, NULL, NULL, NULL) == SQLITE_OK);
}
static int scalar(RFStore *db, const char *query)
{
  sqlite3_stmt *q = NULL;
  assert(sqlite3_prepare_v2(db->db, query, -1, &q, NULL) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW);
  int value = sqlite3_column_int(q, 0);
  sqlite3_finalize(q);
  return value;
}
static void seed(RFStore *db)
{
  sql(db, "INSERT INTO rec_state(stage,status,next) VALUES(0,'ready','aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:6');"
          "INSERT INTO rec_pod_state VALUES(0,'ready',7);"
          "INSERT INTO rec_sources(stage,id,title) VALUES(0,'show','News label');"
          "INSERT INTO rec_shows VALUES(0,'show','Podcast label',1,1);"
          "INSERT INTO rec_items(stage,id,source,title,read) VALUES"
          "(0,'" A "','show','First',0),(0,'" B "','show','Unavailable next',0),"
          "(0,'" C "','show','Last',0),(0,'" D "','show','Outside queue',0);"
          "INSERT INTO rec_podcasts(stage,id,ref,duration,position,ordinal) VALUES"
          "(0,'" A "','" REF "',900,20,1),(0,'" B "','',0,0,2),(0,'" C "','" REF "',9000,500,3),"
          "(0,'" D "','" REF "',1500,40,0),(1,'" D "','" REF "',1500,100,2);"
          "INSERT INTO rec_pod_order SELECT stage,id,ordinal FROM rec_podcasts WHERE ordinal>0;");
}

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
static void projection_and_order(RFStore *db)
{
  RFMediaEntry e;
  assert(rf_podcast_player_entry(db, A, &e) == RF_MEDIA_OK);
  assert(!strcmp(e.label.item.scope, "podcast") && e.bookmark_ms == 20 && e.duration_ms == 900);
  assert(!strcmp(e.label.channel, "Podcast label"));
  assert(rf_podcast_player_entry(db, D, &e) == RF_MEDIA_OK && !strcmp(e.label.item.id, D));
  assert(rf_podcast_player_entry(db, B, &e) == RF_MEDIA_OK && !strcmp(e.label.item.id, B));
  assert(rf_podcast_player_entry(db, C, &e) == RF_MEDIA_OK && e.bookmark_ms == 500);
  assert(rf_podcast_player_entry(db, "missing", &e) == RF_MEDIA_EMPTY);
  assert(scalar(db, "SELECT count(*) FROM outbox") == 0); /* Metadata reads don't play. */

}

static void offline_intents_survive_reopen(RFStore *db, const char *file)
{
  RFMediaObservation o = {.kind = RF_MEDIA_OBS_PAUSE, .item = {"podcast", A}, .position_ms = 899,
      .duration_ms = 900, .bookmark = RF_MEDIA_BOOKMARK_CLEAR};
  sql(db, "CREATE TEMP TRIGGER unavailable BEFORE INSERT ON noc_intents BEGIN SELECT raise(ABORT,'offline write error'); END");
  assert(rf_podcast_player_intent(db, &o) == RF_MEDIA_BUSY);
  assert(scalar(db, "SELECT count(*) FROM outbox") == 0);
  sql(db, "DROP TRIGGER unavailable");
  assert(rf_podcast_player_intent(db, &o) == RF_MEDIA_OK);
  o.kind = RF_MEDIA_OBS_SEEK;
  o.position_ms = 123000;
  o.duration_ms = 600000;
  o.bookmark = RF_MEDIA_BOOKMARK_SET;
  assert(rf_podcast_player_intent(db, &o) == RF_MEDIA_OK);
  assert(scalar(db, "SELECT seen FROM rec_visible WHERE id='" A "'") == 0);
  o.kind = RF_MEDIA_OBS_COMPLETE;
  assert(rf_podcast_player_intent(db, &o) == RF_MEDIA_OK);
  rf_store_close(db);
  assert(rf_store_open(db, file) == SQLITE_OK && rf_noc_outbox_init(db));
  assert(scalar(db, "SELECT count(*) FROM outbox WHERE body='checkpoint'") == 2);
  assert(scalar(db, "SELECT count(*) FROM noc_intents WHERE json_extract(payload,'$.positionMs')=0 AND json_extract(payload,'$.durationMs')=900") == 1);
  assert(scalar(db, "SELECT count(*) FROM noc_intents WHERE json_extract(payload,'$.positionMs')=123000 AND json_extract(payload,'$.durationMs')=600000") == 1);
  assert(scalar(db, "SELECT count(*) FROM outbox WHERE body='complete'") == 1);
  assert(scalar(db, "SELECT seen FROM rec_visible WHERE id='" A "'") == 1);
  assert(scalar(db, "SELECT ordinal FROM rec_podcasts WHERE id='" A "'") == 0);
  assert(scalar(db, "SELECT position FROM rec_podcasts WHERE id='" A "'") == 20); /* Confirmed, not optimistic. */
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

int main(void)
{
  RFStore db;
  char file[] = "db-XXXXXX"; /* Run with an isolated test working directory. */
  int fd = mkstemp(file);
  assert(fd >= 0 && close(fd) == 0);
  assert(rf_store_open(&db, file) == SQLITE_OK && rf_noc_outbox_init(&db));
  seed(&db);
  projection_and_order(&db);
  offline_intents_survive_reopen(&db, file);
  rf_store_close(&db);
  assert(unlink(file) == 0);
}
