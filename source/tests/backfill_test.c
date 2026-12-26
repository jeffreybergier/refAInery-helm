#include "noc_sync.h"
#include "noc_assets.h"
#include "noc_outbox.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KEY "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
static int calls, changed, fail, removed, empty, long_page;
static RFStore db;

int rf_noc_request(const RFNoc *noc, const char *path, const char *body, RFResponse *r)
{
  if (noc->origin) {
    if (!body) {
      assert(strstr(path, "/api/mess/send-status?operationId=") == path);
      r->status = 404;
    } else {
      assert(!strcmp(path, "/api/mess/send"));
      const char *op = strstr(body, "\"operationId\":\"");
      assert(op);
      char reply[256];
      snprintf(reply, sizeof reply, "{\"operationId\":\"%.50s\",\"id\":\"room\",\"status\":\"matrix-accepted\",\"eventId\":\"$echo\"}", op + 15);
      r->status = 200; r->data = strdup(reply); r->length = strlen(reply);
    }
    return 1;
  }
  assert(!body && sqlite3_get_autocommit(db.db));
  const char *json = NULL;
  static char response[80000];
  if (!strcmp(path, "/api/mess/conversations")) {
    json = long_page ? "{\"conversations\":[{\"id\":\"deep\",\"title\":\"Deep\"}]}" :
      empty == 1 ? "{\"stale\":true,\"conversations\":[]}" :
      empty == 2 ? "{\"conversations\":[]}" : changed ? "{\"conversations\":[{\"id\":\"room\",\"title\":\"A\",\"timestamp\":1700000000001,\"historyRevision\":2}]}" :
      "{\"conversations\":[{\"id\":\"room\",\"title\":\"A\",\"timestamp\":1700000000001}]}";
  } else if (!strcmp(path, "/api/sync")) {
    json = "event: snapshot\ndata: {\"cursor\":\"a\",\"requests\":[{\"id\":\"request-old\"}],\"sessions\":[{\"session\":{\"key\":\"" KEY "\",\"modified\":1,\"title\":\"Child\",\"managed\":{\"depth\":1}}}]}\n\n";
  } else if (!strcmp(path, "/api/sync?cursor=a") && removed) {
    json = "event: change\ndata: {\"cursor\":\"b\",\"requests\":[],\"upserts\":[],\"removals\":[\"" KEY "\"]}\n\n";
  } else {
    calls++;
    if (long_page) {
      char expected[100] = "/api/mess/history?id=deep";
      if (long_page > 1) snprintf(expected, sizeof expected, "/api/mess/history?id=deep&from=%d", long_page);
      assert(!strcmp(path, expected));
      snprintf(response, sizeof response,
        "{\"messages\":[{\"id\":\"$%d\",\"sender\":\"s\",\"text\":\"page\"}],\"next\":\"%d\"}",
        long_page, long_page + 1);
      json = long_page == 13 ? "{\"messages\":[],\"next\":null}" : response;
      ++long_page;
    } else if (!strcmp(path, "/api/mess/history?id=room"))
      json = changed ? "{\"messages\":[{\"id\":\"$new\",\"sender\":\"S\",\"text\":\"new\"},{\"id\":\"$one\",\"sender\":\"S\",\"text\":\"one\"}],\"next\":\"not-needed\"}" :
        "{\"messages\":[{\"id\":\"$one\",\"sender\":\"S\",\"text\":\"one\",\"media\":{\"kind\":\"sticker\",\"available\":true}}],\"next\":\"a+b\"}";
    else if (!strcmp(path, "/api/mess/history?id=room&from=a%2Bb"))
      json = fail ? "{\"messages\":[{\"id\":\"bad\"}]}" :
        "{\"messages\":[{\"id\":\"$two\",\"sender\":\"S\",\"text\":\"two\"}]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "/statistics")) {
      snprintf(response, sizeof response, "{\"spanMs\":123,\"usage\":{\"records\":42},\"extra\":\"%070000d\"}", 1);
      json = response;
    } else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=text&tier=4&order=desc&offset=0"))
      json = "{\"cursor\":\"thinking\",\"entries\":[{\"line\":3,\"title\":\"Thought\",\"body\":[{\"text\":\"expanded\"}]}]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=text&tier=4&order=desc&after=thinking"))
      json = "{\"cursor\":\"thinking\",\"entries\":[]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=text&tier=3&order=desc&offset=0"))
      json = "{}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=text&tier=2&order=desc&offset=0"))
    {
      snprintf(response, sizeof response, "{\"cursor\":\"t\",\"entries\":[{\"line\":1,\"title\":\"T\",\"body\":[{\"text\":\"%04000d\"},{\"text\":\"雪\"}]}]}", 1);
      json = response;
    }
  }
  assert(json);
  r->data = strdup(json); r->length = strlen(json); r->status = 200;
  return 1;
}
int rf_noc_request_kind(const RFNoc *n, const char *path, const char *kind,
                        const char *body, RFResponse *r)
{
  if (!strcmp(kind, "cancel") || !strcmp(kind, "wrap-up")) {
    assert(body && !strcmp(body, "{}"));
    r->status = 200;
    return 1;
  }
  return rf_noc_request(n, path, body, r);
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }

static int count(const char *query)
{
  sqlite3_stmt *q = NULL;
  assert(sqlite3_prepare_v2(db.db, query, -1, &q, NULL) == SQLITE_OK);
  assert(sqlite3_step(q) == SQLITE_ROW);
  int n = sqlite3_column_int(q, 0);
  sqlite3_finalize(q);
  return n;
}

int main(void)
{
  char file[] = "/tmp/helm-backfill-XXXXXX";
  int fd = mkstemp(file);
  assert(fd >= 0); close(fd);
  RFNoc noc = {0};
  assert(rf_noc_action(&noc, "cancel", "/api/requests/request-a/cancel", NULL) == RF_ACTION_ACCEPTED);
  assert(rf_noc_action(&noc, "wrap-up", "/api/requests/request-a/wrap-up", NULL) == RF_ACTION_ACCEPTED);
  assert(rf_store_open(&db, file) == SQLITE_OK);
  assert(sqlite3_exec(db.db, "CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,cursor TEXT NOT NULL,older INTEGER NOT NULL);"
    "INSERT INTO noc_transcripts VALUES('old','saved',12)", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_outbox_init(&db));
  RFNoc remote = {.origin="https://fixture.invalid"};
  assert(sqlite3_exec(db.db, "INSERT INTO noc_targets VALUES(1,'room','matrix','test',1)", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_store_draft_set(&db, RF_MESS, "room", "hello") == SQLITE_OK);
  assert(rf_noc_queue(&db, RF_MESS, "room", "hello", NULL));
  assert(count("SELECT count(*) FROM drafts WHERE thread='room'") == 0);
  assert(sqlite3_exec(db.db, "UPDATE outbox SET state=2", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_dispatch(&remote, &db));
  RFSend sent[1]; size_t sent_n;
  assert(rf_store_outbox(&db, RF_MESS, "room", sent, 1, &sent_n) == SQLITE_OK && sent_n == 1 && sent[0].status == RF_ACCEPTED);
  assert(rf_store_entry(&db, RF_MESS, "room", "$echo", 1, "Me", "hello") == SQLITE_OK);
  assert(rf_store_outbox(&db, RF_MESS, "room", sent, 1, &sent_n) == SQLITE_OK && !sent_n);
  assert(sqlite3_exec(db.db, "DELETE FROM entries; DELETE FROM outbox; DELETE FROM noc_intents; DELETE FROM noc_targets", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_tier(&db, "old") == 1 && count("SELECT older FROM noc_transcripts WHERE cursor='saved'") == 12);
  assert(rf_noc_mess(&noc, &db));
  RFHistoryChange change;
  assert(rf_noc_backfill(&noc, &db, 100, &change) && calls == 1);
  assert(change.module == RF_MESS && !strcmp(change.id, "room"));
  RFAsset art;
  assert(rf_asset_next(&db, 100, &art) && art.kind == RF_VISUAL);
  assert(!strcmp(art.room, "room") && !strcmp(art.event, "$one") && art.part == -1);
  rf_store_close(&db);
  assert(rf_store_open(&db, file) == SQLITE_OK && rf_noc_outbox_init(&db));
  assert(rf_noc_mess(&noc, &db) && rf_noc_floor(&noc, &db));
  fail = 1;
  assert(rf_noc_backfill(&noc, &db, 101, &change));
  assert(change.module == RF_FLOOR && !strcmp(change.id, KEY));
  assert(count("SELECT count(*) FROM requests") == 1);
  assert(count("SELECT length(body) FROM entries WHERE module=2 AND substr(body,-2)=char(10)||'雪'") == 4002);
  assert(rf_noc_backfill(&noc, &db, 101, &change) && !change.id[0]);
  assert(!rf_noc_backfill(&noc, &db, 102, &change) && calls == 3);
  assert(count("SELECT count(*) FROM entries") == 2);
  fail = 0;
  assert(rf_noc_backfill(&noc, &db, 200, &change) && calls == 4);
  assert(count("SELECT count(*) FROM entries WHERE module=1") == 2);
  int writes = sqlite3_total_changes(db.db);
  assert(rf_noc_mess(&noc, &db) && !rf_noc_backfill(&noc, &db, 201, &change));
  assert(sqlite3_total_changes(db.db) == writes);
  changed = 1;
  assert(rf_noc_mess(&noc, &db) && rf_noc_backfill(&noc, &db, 202, &change));
  assert(count("SELECT count(*) FROM entries WHERE module=1") == 3);
  int prior_calls = calls;
  char lines[14][128];
  assert(rf_noc_statistics(&noc, &db, KEY));
  assert(rf_noc_statistics_render(&db, KEY, lines, 14) >= 2 && !strcmp(lines[1], "Records: 42"));
  assert(rf_noc_tier(&db, KEY) == 2);
  assert(rf_noc_change_tier(&noc, &db, KEY, 4));
  assert(count("SELECT count(*) FROM entries WHERE module=2") == 1);
  assert(count("SELECT count(*) FROM entries WHERE body='expanded'") == 1);
  assert(!rf_noc_change_tier(&noc, &db, KEY, 3));
  assert(rf_noc_tier(&db, KEY) == 4 && rf_noc_refresh_head(&noc, &db, RF_FLOOR, KEY));
  calls = prior_calls;
  removed = 1;
  assert(rf_noc_floor(&noc, &db));
  assert(count("SELECT count(*) FROM entries WHERE module=2") == 0);
  assert(count("SELECT count(*) FROM requests") == 0);
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE module=2") == 0);
  assert(!rf_noc_backfill(&noc, &db, 203, &change) && calls == 5);
  empty = 1;
  assert(rf_noc_mess(&noc, &db) && count("SELECT count(*) FROM entries") == 3);
  empty = 2;
  assert(rf_noc_mess(&noc, &db));
  assert(count("SELECT count(*) FROM entries") == 0);
  assert(count("SELECT count(*) FROM noc_history_jobs") == 0);
  assert(count("SELECT count(*) FROM noc_targets") == 0);
  assert(count("SELECT count(*) FROM noc_assets") == 0);
  /* An upgraded installation can resume FLOOR without another snapshot. */
  assert(rf_store_thread(&db, RF_FLOOR, KEY, 10, "Previously cached") == SQLITE_OK);
  assert(sqlite3_exec(db.db, "DROP TABLE noc_history_jobs", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_outbox_init(&db));
  assert(rf_noc_backfill(&noc, &db, 204, &change) && change.module == RF_FLOOR);
  assert(rf_noc_outbox_init(&db) && !rf_noc_backfill(&noc, &db, 205, &change));
  long_page = 1;
  assert(rf_noc_mess(&noc, &db));
  for (int i = 1; i <= 13; ++i) {
    assert(rf_noc_backfill(&noc, &db, 206, &change) && long_page == i + 1);
    if (i == 8) {
      rf_store_close(&db);
      assert(rf_store_open(&db, file) == SQLITE_OK && rf_noc_outbox_init(&db));
    }
  }
  assert(!rf_noc_backfill(&noc, &db, 207, &change));
  assert(count("SELECT count(*) FROM entries WHERE thread='deep'") == 12);
  rf_store_close(&db); unlink(file);
  puts("backfill-test ok");
}
