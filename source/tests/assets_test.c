#include "noc_assets.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RFStore db;
static RFAsset key = { .room = "A", .part = -1 };
static const char bytes[] = "abcd";

static void put(const char *event, int kind, int stamp)
{
  strcpy(key.event, event);
  key.kind = kind;
  assert(rf_asset_save(&db, &key, bytes, 4, stamp, 10));
}
static int hit(const char *event, int stamp)
{
  strcpy(key.event, event);
  size_t n = 0;
  char *copy = rf_asset_read(&db, &key, stamp, &n);
  if (!copy) return 0;
  assert(n == 4 && !memcmp(copy, bytes, n));
  free(copy);
  return 1;
}
int main(void)
{
  assert(RF_ORIGINAL_BYTES == 2147483648LL && RF_VISUAL_BYTES == 536870912LL);
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_assets_init(&db));
  put("owned", RF_OWNED, 1);
  put("file", RF_ORIGINAL, 2);
  put("first", RF_VISUAL, 3);
  put("second", RF_VISUAL, 4);
  assert(hit("first", 5));
  put("third", RF_VISUAL, 6);
  assert(hit("first", 7) && !hit("second", 7) && hit("third", 7));
  assert(hit("file", 7) && hit("owned", 7));
  strcpy(key.room, "B");
  assert(!hit("owned", 7));
  strcpy(key.room, "A");
  assert(rf_assets_clear(&db));
  assert(!hit("file", 9) && !hit("first", 9) && hit("owned", 9));
  RFAsset work;
  assert(!rf_asset_next(&db, 10, &work));
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_VISUAL));
  assert(rf_asset_next(&db, 10, &work) && !strcmp(work.event, "$sticker"));
  assert(rf_asset_defer(&db, &work, 40));
  assert(!rf_asset_next(&db, 11, &work) && rf_asset_next(&db, 40, &work));
  put("$sticker", RF_VISUAL, 41);
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_VISUAL));
  assert(!rf_asset_next(&db, 42, &work));
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_OWNED));
  assert(rf_assets_clear(&db) && hit("$sticker", 43));
  /* Multiple authorized LINE rooms must not multiply pack storage. */
  assert(sqlite3_exec(db.db,
    "INSERT INTO noc_targets VALUES(1,'A','line','one',1),(1,'B','line','one',1),(1,'C','line','two',1)",
    NULL, NULL, NULL) == SQLITE_OK);
  key.part = 0;
  put("pack:p/x", RF_OWNED, 50);
  assert(rf_asset_schedule(&db, "B", "pack:p/x", 0, RF_OWNED));
  assert(rf_asset_schedule(&db, "C", "pack:p/x", 0, RF_OWNED));
  strcpy(key.room, "B");
  assert(rf_asset_share(&db, &key) && hit("pack:p/x", 51));
  strcpy(key.room, "C");
  assert(!rf_asset_share(&db, &key) && !hit("pack:p/x", 51));
  assert(sqlite3_exec(db.db, "DELETE FROM noc_assets WHERE room='A'", NULL, NULL, NULL) == SQLITE_OK);
  strcpy(key.room, "B");
  assert(hit("pack:p/x", 52));
  /* A REC publication is a manifest, not a request to refill evictions. */
  assert(sqlite3_exec(db.db,"CREATE TEMP TABLE rec_art_stage(id TEXT PRIMARY KEY);"
    "INSERT INTO rec_art_stage VALUES('rca_a'),('rca_b')",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_art_publish(db.db)==SQLITE_OK);
  assert(rf_asset_next(&db,60,&work) && !strcmp(work.room,"C"));
  assert(rf_asset_defer(&db,&work,120) && !rf_asset_next(&db,60,&work));
  assert(rf_art_next(&db,60,&work) && work.kind==RF_VISUAL && work.part==RF_ART_PART);
  assert(rf_asset_defer(&db,&work,100));
  RFAsset retry=work;
  assert(rf_art_next(&db,60,&work) && strcmp(retry.event,work.event));
  assert(rf_asset_save(&db,&work,bytes,4,61,10));
  put("chat1", RF_VISUAL, 62);
  put("chat2", RF_VISUAL, 63);
  RFArtworkCounts counts;
  assert(rf_art_publish(db.db)==SQLITE_OK && rf_art_counts(&db,&counts));
  assert(!counts.cached && !counts.pending && counts.deferred==1);
  assert(!rf_art_next(&db,99,&work) && rf_art_next(&db,100,&work) && !strcmp(retry.event,work.event));
  assert(sqlite3_exec(db.db,"DELETE FROM rec_art_stage;INSERT INTO rec_art_stage VALUES('rca_new')",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_art_publish(db.db)==SQLITE_OK && rf_art_counts(&db,&counts));
  assert(!counts.deferred && counts.pending==1 && rf_art_next(&db,100,&work) && !strcmp(work.event,"rca_new"));
  assert(hit("chat2",101));
  rf_store_close(&db);
  puts("assets-test ok");
}
