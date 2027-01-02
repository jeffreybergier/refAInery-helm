#include "noc_sync.h"
#include "noc_assets.h"
#include "noc_outbox.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "parts.h"
#include "floor_permissions.h"

#define KEY "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
static int calls, changed, fail, removed, empty, long_page;
static RFStore db;
static int image_grant=1,image_posts,image_checks,image_response,image_missing;
static const char *image_status="matrix-accepted";

int rf_noc_request(const RFNoc *noc, const char *path, const char *body, RFResponse *r)
{
  if (noc->origin && !strcmp(noc->origin,"images")) {
    char reply[512];
    if (!strcmp(path,"/api/mess/conversations")) {
      snprintf(reply,sizeof reply,"{\"conversations\":[{\"id\":\"room\",\"title\":\"A\",\"provider\":\"line\",\"account\":\"a\",\"sendImage\":%s}]}",image_grant ? "true" : "\"true\"");
    } else if (body) {
      assert(!strcmp(path,"/api/mess/send-image") && (image_posts || strlen(body)>11184810) && !strstr(body,"provider"));
      assert(strstr(body,"\"image\":\"iVBORw0KGgo") && strstr(body,"\"id\":\"room\""));
      ++image_posts; r->status=image_response; return image_response!=0;
    } else {
      const char *op=strstr(path,"operationId=");
      assert(op && strstr(path,"send-status")); ++image_checks;
      if (image_missing) { r->status=404; return 1; }
      snprintf(reply,sizeof reply,"{\"operationId\":\"%s\",\"id\":\"room\",\"status\":\"%s\",\"eventId\":\"$image\"}",op+12,image_status);
    }
    r->status=200; r->length=strlen(reply); r->data=strdup(reply); return 1;
  }
  if (!strcmp(path,"/api/roots")) {
    assert(!body && sqlite3_get_autocommit(db.db));
    r->data=strdup("{\"defaultRoot\":\"local\",\"roots\":[\"paid\",\"local\"],\"agents\":[{\"id\":\"worker\",\"thinkingLevels\":[\"off\",\"high\"],\"thinkingLevel\":\"high\"},{\"id\":\"paid\",\"name\":\"Paid\",\"allowedAgents\":[\"worker\"],\"thinkingLevels\":[\"high\",\"max\"],\"thinkingLevel\":\"high\"},{\"id\":\"local\",\"name\":\"Local\"}]}");
    r->length=strlen(r->data); r->status=200; return 1;
  }
  if (noc->origin && !strncmp(noc->origin, "mail", 4)) {
    assert(!body && sqlite3_get_autocommit(db.db));
    if (!strcmp(noc->origin,"mail-denied") && strstr(path,"/mail/content?")) {
      r->status=403;
      return 1;
    }
    const char *reply = !strcmp(noc->origin,"mail-empty") ? "{\"profile\":\"rf-md-1\",\"revision\":\"" KEY "\",\"accounts\":[]}" :
      !strcmp(noc->origin,"mail-bad") ? "{\"profile\":\"rf-md-1\",\"revision\":\"" KEY "\",\"accounts\":[{}]}" :
      strstr(path,"?page=") ? "{\"messages\":[{\"id\":\"1\",\"ref\":\"" KEY "\",\"subject\":\"Test\",\"hydrate\":true}]}" :
      strstr(path,"&since=") && !strcmp(noc->origin,"mail-again") ?
        "{\"unchanged\":true,\"revalidate\":[\"" KEY "\"]}" :
      strstr(path,"?bodies=") && !strcmp(noc->origin,"mail-denied") ?
        "{\"bodies\":[{\"ref\":\"" KEY "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\","
        "\"revision\":\"" KEY "\",\"bytes\":6,\"assets\":[]}}]}" :
      strstr(path,"?bodies=") && !strcmp(noc->origin,"mail-pending") ?
        "{\"bodies\":[{\"ref\":\"" KEY "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"pending\"}}]}" :
      strstr(path,"?bodies=") && !strcmp(noc->origin,"mail-gone") ?
        "{\"bodies\":[{\"ref\":\"" KEY "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"unavailable\"}}]}" :
      strstr(path,"?bodies=") ? "{\"bodies\":[{\"ref\":\"" KEY "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"8bfc494501373bbc80f8b8884d824b794413b43968aa349283c7e360c5d824b2\",\"bytes\":6,\"offset\":0,\"nextOffset\":null,\"markdown\":\"Letter\",\"assets\":[]}}]}" :
      "{\"profile\":\"rf-md-1\",\"revision\":\"" KEY "\",\"accounts\":[{\"name\":\"a\",\"local\":true,\"folders\":[{\"id\":\"f\",\"name\":\"Posteingang\",\"role\":\"inbox\",\"unread\":17,\"pages\":[{\"key\":\"" KEY "\",\"archive\":false}]}]}]}";
    r->data=strdup(reply); r->length=strlen(reply); r->status=200; return 1;
  }
  if (noc->origin && !strcmp(noc->origin, "offline")) return 0;
  if (noc->origin && !strcmp(noc->origin, "expired")) { r->status = 401; return 1; }
  if (noc->origin && !strcmp(noc->origin, "crash")) {
    assert(body && sqlite3_get_autocommit(db.db));
    if (!strcmp(path,"/api/requests")) {
      assert(strstr(body,"\"root\":\"paid\"") && strstr(body,"\"priority\":\"background\""));
      assert(strlen(body)>65536 && strstr(body,"xxx雪\""));
      assert(strstr(body,"\"timeBound\":\"4h\"") && strstr(body,"\"paid\":\"max\"") && strstr(body,"\"worker\":\"off\""));
    }
    else assert(!strstr(body,"\"root\":"));
    _exit(73); /* server received POST, client dies before recording ACK */
  }
  if (noc->origin && !strcmp(noc->origin, "recover")) {
    char reply[256];
    if (!body) {
      const char *op = strstr(path, "operationId=");
      assert(op && strstr(path, "send-status"));
      snprintf(reply, sizeof reply, "{\"operationId\":\"%s\",\"id\":\"room\",\"status\":\"matrix-accepted\"}", op + 12);
      r->status = 200;
    } else {
      sqlite3_stmt *q = NULL;
      assert(sqlite3_prepare_v2(db.db, "SELECT payload FROM noc_intents JOIN outbox USING(operation) WHERE state=1", -1, &q, NULL) == SQLITE_OK);
      assert(sqlite3_step(q) == SQLITE_ROW && !strcmp(body, (const char *)sqlite3_column_text(q, 0)));
      sqlite3_finalize(q);
      const char *op = strstr(body, "\"operationId\":\"");
      assert(op && !strstr(path, "prompt") && !strstr(path, "mess"));
      snprintf(reply, sizeof reply, "{\"operationId\":\"%.50s\",\"status\":\"queued\",\"replyAccepted\":true,\"steeringAccepted\":true}", op + 15);
      r->status = 202;
    }
    r->data = strdup(reply); r->length = strlen(reply);
    return 1;
  }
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
      "{\"conversations\":[{\"id\":\"room\",\"title\":\"A\",\"timestamp\":1700000000001,\"receiptRevision\":3,"
      "\"receipts\":[{\"reader\":\"@ken:test\",\"event\":\"$one\",\"name\":\"Ken\",\"scope\":\"\"}]}]}";
  } else if (!strcmp(path, "/api/sync?once=1")) {
    json = "event: snapshot\ndata: {\"cursor\":\"a\",\"requests\":[{\"id\":\"request-old\"}],\"sessions\":[{\"session\":{\"key\":\"" KEY "\",\"modified\":1,\"title\":\"Child\",\"keepForever\":false,\"expiringSince\":1700000000000,\"deleteAt\":1700864000000,\"managed\":{\"depth\":1,\"agentId\":\"agent-002\",\"status\":\"running\",\"rosterStatus\":\"queued\"}}}]}\n\n";
  } else if (!strcmp(path, "/api/sync?once=1&cursor=b")) {
    json = removed==4 ? "event: snapshot\ndata: {\"cursor\":\"c\",\"sessions\":[],\"requests\":[],\"more\":true}\n\n" :
      removed==2 ? "event: reset\ndata: {}\n\nevent: snapshot\ndata: {\"cursor\":\"c\",\"sessions\":[]}\n\n" :
      "event: reset\ndata: {}\n\nevent: snapshot\ndata: {\"cursor\":\"c\",\"sessions\":[],\"requests\":[]}\n\n";
  } else if (!strcmp(path, "/api/sync?once=1&cursor=a") && removed) {
    json = "event: change\ndata: {\"cursor\":\"b\",\"requests\":[],\"upserts\":[],\"removals\":[\"" KEY "\"]}\n\n";
  } else {
    calls++;
    if (long_page) {
      char expected[100] = "/api/mess/history?id=deep&format=doc-v1";
      if (long_page > 1) snprintf(expected, sizeof expected, "/api/mess/history?id=deep&format=doc-v1&from=%d", long_page);
      assert(!strcmp(path, expected));
      int first=(long_page-1)*30;
      int end=first+30<4096 ? first+30 : 4096;
      int used=snprintf(response,sizeof response,"{\"messages\":[");
      for (int i=first;i<end;++i) {
        used+=snprintf(response+used,sizeof response-used,
          "%s{\"id\":\"$%d\",\"sender\":\"s\",\"text\":\"page\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"47d86dc89b69f54e5c6c63bd05af2c485035d6c9352e02ec8cc7ad89571e680a\",\"bytes\":4,\"offset\":0,\"nextOffset\":null,\"markdown\":\"page\",\"assets\":[]}}",i==first ? "" : ",",i);
        assert((size_t)used<sizeof response);
      }
      if (end<4096) snprintf(response+used,sizeof response-used,"],\"next\":\"%d\"}",long_page+1);
      else strcpy(response+used,"],\"next\":null}");
      json=response;
      ++long_page;
    } else if (!strcmp(path, "/api/mess/history?id=room&format=doc-v1"))
      json = changed ? "{\"messages\":[{\"id\":\"$new\",\"sender\":\"S\",\"text\":\"new\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"c47b345a5e3a17520c7462c813aaf69ec81a079739731ea42cb5bc929d35bd2e\",\"bytes\":3,\"offset\":0,\"nextOffset\":null,\"markdown\":\"new\",\"assets\":[]}},{\"id\":\"$one\",\"sender\":\"S\",\"text\":\"one\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"6a1575b525c6606a02c201a6d4cb643160618990799a158de125135080289268\",\"bytes\":3,\"offset\":0,\"nextOffset\":null,\"markdown\":\"one\",\"assets\":[]}}],\"next\":\"not-needed\"}" :
        "{\"messages\":[{\"id\":\"$one\",\"sender\":\"S\",\"text\":\"one\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"6a1575b525c6606a02c201a6d4cb643160618990799a158de125135080289268\",\"bytes\":3,\"offset\":0,\"nextOffset\":null,\"markdown\":\"one\",\"assets\":[]},\"media\":{\"kind\":\"sticker\",\"available\":true}}],\"next\":\"a+b\"}";
    else if (!strcmp(path, "/api/mess/history?id=room&format=doc-v1&from=a%2Bb"))
      json = fail ? "{\"messages\":[{\"id\":\"bad\"}]}" :
        "{\"messages\":[{\"id\":\"$two\",\"sender\":\"S\",\"text\":\"two\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"528b244c5d2865a829c125301e2e0f864842b2b1b1685b830e40a85893f594e8\",\"bytes\":3,\"offset\":0,\"nextOffset\":null,\"markdown\":\"two\",\"assets\":[]}}]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "/statistics")) {
      snprintf(response, sizeof response, "{\"spanMs\":123,\"usage\":{\"records\":42,\"metrics\":{\"input\":{\"recorded\":40,\"value\":210}}},"
        "\"activity\":{\"widthMs\":1000,\"buckets\":[{\"responses\":2,\"toolCalls\":4}]},"
        "\"rollup\":{\"usage\":{\"records\":55}},\"extra\":\"%070000d\"}", 1);
      json = response;
    } else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=doc-v1&tier=4&order=desc&errors=1&offset=0"))
      json = "{\"cursor\":\"thinking\",\"entries\":[{\"line\":3,\"kind\":\"thinking\",\"timestamp\":\"2026-01-01T00:00:00.123Z\",\"title\":\"Thought\",\"body\":[{\"format\":\"document\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"72e0d382802f0b0b62aaf3bcdfa3c651bf44fd577e56c2b93c68987190cbe103\",\"bytes\":8,\"offset\":0,\"nextOffset\":null,\"markdown\":\"expanded\",\"assets\":[]}}]}]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=doc-v1&tier=4&order=desc&after=thinking"))
      json = "{\"cursor\":\"thinking\",\"entries\":[]}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=doc-v1&tier=3&order=desc&offset=0"))
      json = "{}";
    else if (!strcmp(path, "/api/pi-sessions/" KEY "?format=doc-v1&tier=2&order=desc&errors=1&offset=0") ||
             !strcmp(path, "/api/pi-sessions/" KEY "?format=doc-v1&tier=2&order=desc&offset=0"))
    {
      snprintf(response, sizeof response, "{\"cursor\":\"t\",\"entries\":[{\"line\":1,\"title\":\"T\",\"body\":[{\"format\":\"document\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"514bacd67800271f0197cb76f8300773b6af316952c6eeae4b85e9c7f3e9b89b\",\"bytes\":4000,\"offset\":0,\"nextOffset\":null,\"markdown\":\"%04000d\",\"assets\":[]}},{\"format\":\"document\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"752091e73bf307482f0e24eb7fd9c8473d535616b1730d21d2d36323fc62a687\",\"bytes\":3,\"offset\":0,\"nextOffset\":null,\"markdown\":\"雪\",\"assets\":[]}}]}]}", 1);
      json = response;
    }
  }
  if (!json) fprintf(stderr,"Unexpected fixture request: %s\n",path);
  assert(json);
  r->data = strdup(json); r->length = strlen(json); r->status = 200;
  return 1;
}
int rf_noc_request_kind(const RFNoc *n, const char *path, const char *kind,
                        const char *body, RFResponse *r)
{
  if (!strcmp(kind,"mess-mail")) {
    assert(!strcmp(path,"/api/mess/mail"));
    assert(strstr(body,"\"account\":\"a\"") && strstr(body,"\"mailbox\":\"f\"") && strstr(body,"\"id\":\"1\""));
    r->status=200;
    r->data=strdup(!strcmp(n->origin,"unknown") ? "{}" : "{\"status\":\"queued\"}");
    r->length=strlen(r->data);
    return 1;
  }
  if (!strcmp(kind, "cancel") || !strcmp(kind, "wrap-up")) {
    static char last[100];
    assert(body && !strncmp(body,"{\"operationId\":\"",16) && strlen(body)>40 && strcmp(last,body));
    snprintf(last,sizeof last,"%s",body);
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

#include "image_send_test.h"

int main(void)
{
  image_sends();
  RFSend preview = { .artwork = "[{\"pack\":\"sticker-42\",\"asset\":\"heart\"}]" };
  rf_noc_project_art(&preview);
  assert(preview.art_n == 1 && preview.art[0].sticker && !strcmp(preview.art[0].asset, "heart"));
  strcpy(preview.text, "🎉雪");
  strcpy(preview.artwork, "[{\"pack\":\"emoji-test\",\"asset\":\"grin\",\"at\":2}]");
  rf_noc_project_art(&preview);
  assert(preview.art_n == 1 && !preview.art[0].sticker && preview.art[0].byte == 4);
  strcpy(preview.artwork, "[{\"pack\":\"emoji-test\",\"asset\":\"grin\",\"at\":1}]");
  rf_noc_project_art(&preview);
  assert(!preview.art_n);
  char file[] = "/tmp/helm-backfill-XXXXXX";
  int fd = mkstemp(file);
  assert(fd >= 0); close(fd);
  RFNoc noc = {0};
  assert(rf_noc_action(&noc, "cancel", "/api/requests/request-a/cancel", NULL) == RF_ACTION_ACCEPTED);
  assert(rf_noc_action(&noc, "wrap-up", "/api/requests/request-a/wrap-up", NULL) == RF_ACTION_ACCEPTED);
  /* Pre-tier caches must migrate before FLOOR invalidation is enabled. */
  assert(sqlite3_open(file,&db.db)==SQLITE_OK);
  assert(sqlite3_exec(db.db, "CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,cursor TEXT NOT NULL,older INTEGER NOT NULL);"
    "INSERT INTO noc_transcripts VALUES('old','saved',12)", NULL, NULL, NULL) == SQLITE_OK);
  rf_store_close(&db);
  assert(rf_store_open(&db, file) == SQLITE_OK);
  assert(count("SELECT tier FROM noc_transcripts WHERE id='old'")==1);
  /* Older clients retained the current server revision but dropped unread totals. */
  assert(!sqlite3_exec(db.db,"CREATE TABLE mail_state(revision TEXT PRIMARY KEY);"
    "INSERT INTO mail_state VALUES('" KEY "')",NULL,NULL,NULL));
  RFNoc mail = {.origin="mail"};
  assert(rf_mail_step(&(RFNoc){.origin="mail-again"},&db,1)>0);
  assert(count("SELECT unread FROM mail_counts WHERE a='a' AND f='f'")==17);
  /* Seed an old envelope and the two permitted offline projections. */
  assert(!sqlite3_exec(db.db,
    "INSERT INTO mail_pages VALUES('old','a','f',0,0,1,1);"
    "INSERT INTO mail_items VALUES('old','1','Test','','legacy',1,0);"
    "INSERT INTO mail_items VALUES('old','2','HTML','','other',1,0);"
    "INSERT INTO mail_bodies VALUES('legacy','*literal*','<img>',9);"
    "INSERT INTO mail_bodies VALUES('other','','<p>unsafe</p>',13)",NULL,NULL,NULL));
  RFMailQuery old={.kind=MAIL_READ,.account="a",.folder="f",.key="2"};
  sqlite3_stmt *s=rf_mail_cached(&db,&old);
  assert(s && sqlite3_step(s)==SQLITE_ROW && !sqlite3_column_bytes(s,1) && sqlite3_column_int(s,3)==RF_DOC_RECONNECT);
  sqlite3_finalize(s);
  assert(rf_mail_step(&mail,&db,0)>0);
  old.key[0]='1';
  s=rf_mail_cached(&db,&old);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_STALE &&
         !strcmp((const char *)sqlite3_column_text(s,1),"*literal*"));
  sqlite3_finalize(s);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK);
  RFNoc again={.origin="mail-again"};
  /* First a warm profile upgrade, then a ready document revalidation. */
  for (int current=0;current<2;++current) {
    if (current) assert(rf_mail_step(&again,&db,1)==0);
    assert(rf_mail_step(&(RFNoc){.origin="mail-pending"},&db,0)>0);
    rf_store_close(&db);
    assert(rf_store_open(&db,file)==SQLITE_OK);
    s=rf_mail_cached(&db,&old);
    assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_STALE &&
           !strcmp((const char *)sqlite3_column_text(s,1),current ? "Letter" : "*literal*"));
    sqlite3_finalize(s);
    assert(rf_mail_step(&mail,&db,0)==0);
    assert(count("SELECT count(*) FROM mail_items WHERE retry>0")==1);
    assert(!sqlite3_exec(db.db,"UPDATE mail_items SET retry=1",NULL,NULL,NULL));
    assert(rf_mail_step(&mail,&db,0)>0);
    assert(count("SELECT count(*) FROM documents WHERE state=1 AND markdown='Letter'")==1);
  }
  assert(rf_mail_step(&again,&db,1)==0);
  assert(rf_mail_step(&(RFNoc){.origin="mail-gone"},&db,0)>0);
  assert(!count("SELECT count(*) FROM documents WHERE markdown='Letter'"));
  assert(rf_mail_step(&again,&db,1)==0);
  assert(rf_mail_step(&mail,&db,0)>0);
  assert(rf_mail_step(&mail,&db,0)==0);
  assert(rf_mail_step(&(RFNoc){.origin="mail-bad"},&db,1)<0);
  /* Cached and on-demand account rows expose the same three raw fields. */
  sqlite3_stmt *cached=rf_mail_cached(&db,&(RFMailQuery){.kind=MAIL_ACCOUNTS});
  assert(cached && sqlite3_column_count(cached)==3 && sqlite3_step(cached)==SQLITE_ROW);
  assert(!strcmp((const char *)sqlite3_column_text(cached,2),"local"));
  sqlite3_finalize(cached);
  /* Totals include uncached pages. Names never determine inbox membership. */
  cached=rf_mail_cached(&db,&(RFMailQuery){.kind=MESS_MENU});
  assert(cached && sqlite3_step(cached)==SQLITE_ROW);
  assert(!strcmp((const char *)sqlite3_column_text(cached,0),"a"));
  assert(!strcmp((const char *)sqlite3_column_text(cached,1),"f"));
  assert(sqlite3_column_int(cached,2)==17);
  sqlite3_finalize(cached);
  RFMailQuery query = {.kind=MAIL_READ,.account="a",.folder="f",.key="1"};
  cached=rf_mail_cached(&db,&query);
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && strstr((const char *)sqlite3_column_text(cached,1),"Letter"));
  sqlite3_finalize(cached);
  assert(count("SELECT count(*) FROM documents WHERE markdown='Letter'")==1);
  assert(!count("SELECT count(*) FROM mail_bodies"));
  /* Denial of either the batch or the exact continuation invalidates
   * this placement even if the last usable copy was already stale. */
  for (int continuation=0;continuation<2;continuation++) {
    assert(rf_mail_step(&again,&db,1)==0);
    assert(rf_mail_step(&(RFNoc){.origin="mail-pending"},&db,0)>0);
    assert(!sqlite3_exec(db.db,"UPDATE mail_items SET retry=1",NULL,NULL,NULL));
    RFNoc denied={.origin=continuation ? "mail-denied" : "expired"};
    assert(rf_mail_step(&denied,&db,0)<0);
    cached=rf_mail_cached(&db,&query);
    assert(cached && sqlite3_step(cached)==SQLITE_DONE);
    sqlite3_finalize(cached);
    assert(rf_mail_step(&mail,&db,0)>0);
  }
  RFMailJob action={.target=query,.op=MAIL_SEEN,.seen=1};
  rf_noc_mail_action(&mail,&db,&action);
  assert(action.ok && action.queued);
  cached=rf_mail_cached(&db,&(RFMailQuery){.kind=MAIL_FOLDERS,.account="a"});
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && sqlite3_column_int(cached,3)==16);
  sqlite3_finalize(cached);
  query.kind=MAIL_LIST; query.key[0]=0;
  cached=rf_mail_cached(&db,&query);
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(cached,1),"Test"));
  sqlite3_finalize(cached);
  action.op=MAIL_TRASH;
  rf_noc_mail_action(&(RFNoc){.origin="unknown"},&db,&action);
  assert(!action.ok && count("SELECT count(*) FROM mail_ack WHERE state=1")==1);
  rf_noc_mail_action(&mail,&db,&action);
  assert(action.ok && count("SELECT count(*) FROM mail_items")==1);
  cached=rf_mail_cached(&db,&(RFMailQuery){.kind=MESS_MENU});
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && sqlite3_column_int(cached,2)==16);
  sqlite3_finalize(cached);
  assert(!sqlite3_exec(db.db,"INSERT INTO mail_catalog VALUES('a','another','Inbox','inbox')",NULL,NULL,NULL));
  cached=rf_mail_cached(&db,&(RFMailQuery){.kind=MESS_MENU});
  assert(cached && sqlite3_step(cached)==SQLITE_DONE);
  sqlite3_finalize(cached);
  cached=rf_mail_cached(&db,&query);
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && sqlite3_column_type(cached,1)==SQLITE_NULL);
  sqlite3_finalize(cached);
  assert(sqlite3_exec(db.db,"DELETE FROM mail_items; UPDATE mail_pages SET ready=0,archive=1",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_mail_step(&mail,&db,0)==0);
  cached=rf_mail_cached(&db,&query);
  assert(cached && sqlite3_step(cached)==SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(cached,0),"@" KEY));
  sqlite3_finalize(cached);
  strcpy(query.key,"@" KEY);
  assert(rf_noc_mail(&mail,&db,&query)==2);
  assert(count("SELECT count(*) FROM mail_items")==1);
  assert(rf_mail_step(&(RFNoc){.origin="mail-empty"},&db,1)>0);
  assert(!count("SELECT count(*) FROM mail_bodies"));
  /* A failed photo upgrade must not report success after rollback. */
  assert(sqlite3_exec(db.db, "CREATE INDEX asset_photo_expiry ON entries(time)", NULL, NULL, NULL) == SQLITE_OK);
  assert(!rf_noc_outbox_init(&db) && sqlite3_get_autocommit(db.db));
  assert(sqlite3_exec(db.db, "DROP INDEX asset_photo_expiry", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_outbox_init(&db));
  assert(rf_noc_poll(&(RFNoc){.origin="offline"}, &db, RF_MESS, "") == RF_OFFLINE);
  assert(rf_noc_poll(&(RFNoc){.origin="expired"}, &db, RF_FLOOR, "") == RF_UNAUTHORIZED);
  assert(rf_noc_poll(&(RFNoc){.origin="expired"}, &db, RF_MESS, "room") == RF_UNAUTHORIZED);
  assert(rf_noc_poll(&noc, &db, RF_FLOOR, "bad-id") == RF_STALE);
  RFNoc remote = {.origin="https://fixture.invalid"};
  assert(sqlite3_exec(db.db, "INSERT INTO noc_targets VALUES(1,'room','matrix','test',1)", NULL, NULL, NULL) == SQLITE_OK);
  assert(sqlite3_exec(db.db, "INSERT INTO noc_targets VALUES(2,'" KEY "','','',1);"
    "INSERT INTO noc_history_jobs(module,id,stamp,due,head) VALUES(1,'room',1,-1,'$old');"
    "DROP TABLE IF EXISTS noc_full_body_migration", NULL, NULL, NULL) == SQLITE_OK);
  assert(rf_noc_outbox_init(&db));
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE due=0 AND head='' ") == 1);
  assert(sqlite3_exec(db.db, "DELETE FROM noc_history_jobs", NULL, NULL, NULL) == SQLITE_OK);
  /* A warm V1 upgrade must schedule old unchanged histories without
   * clearing the only usable offline cursor on an interrupted refresh. */
  assert(!sqlite3_exec(db.db,"DELETE FROM noc_full_body_migration WHERE done=3;"
    "INSERT INTO noc_history_jobs(module,id,stamp,due,head) VALUES(2,'old',1,-1,'preserve')",NULL,NULL,NULL));
  assert(rf_noc_outbox_init(&db));
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE due=0 AND head='preserve'")==1);
  assert(count("SELECT older FROM noc_transcripts WHERE cursor='saved'")==12);
  assert(!sqlite3_exec(db.db,"DELETE FROM noc_history_jobs",NULL,NULL,NULL));
  /* Old LINE pages need one full ownership replay, not just the latest page. */
  assert(!sqlite3_exec(db.db,"DELETE FROM noc_full_body_migration WHERE done=4;"
    "INSERT INTO noc_targets VALUES(1,'line','line','test',1);"
    "INSERT INTO noc_history_jobs(module,id,stamp,due,head) VALUES"
    "(1,'line',1,-1,'$head'),(1,'room',1,-1,'$other'),(2,'line',1,-1,'floor')",NULL,NULL,NULL));
  assert(rf_noc_outbox_init(&db));
  assert(count("SELECT count(*) FROM noc_doc_refresh WHERE module=1 AND id='line'")==1);
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE due=0 AND head='$head'")==1);
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE due=-1")==2);
  assert(!sqlite3_exec(db.db,"DELETE FROM noc_doc_refresh; UPDATE noc_history_jobs SET due=-1",NULL,NULL,NULL));
  assert(rf_noc_outbox_init(&db));
  assert(!count("SELECT count(*) FROM noc_doc_refresh"));
  assert(!count("SELECT count(*) FROM noc_history_jobs WHERE due=0"));
  assert(!sqlite3_exec(db.db,"DELETE FROM noc_history_jobs; DELETE FROM noc_targets WHERE id='line'",NULL,NULL,NULL));
  /* The random operation suffix must not order same-second submissions. */
  assert(sqlite3_exec(db.db,
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES"
    "('z',1,'room','first',100,0),('a',1,'room','second',100,0);"
    "INSERT INTO noc_intents(operation,provider,account) VALUES('z','matrix','test'),('a','matrix','test')",
    NULL,NULL,NULL) == SQLITE_OK);
  RFSend ordered[2]; size_t ordered_n;
  assert(rf_store_outbox(&db, RF_MESS, "room", ordered, 2, &ordered_n) == SQLITE_OK);
  assert(ordered_n == 2 && !strcmp(ordered[0].text, "second"));
  assert(rf_noc_dispatch(&(RFNoc){.origin="offline"}, &db));
  assert(count("SELECT count(*) FROM outbox WHERE operation='z' AND state=2") == 1);
  assert(sqlite3_exec(db.db,"DELETE FROM outbox; DELETE FROM noc_intents",NULL,NULL,NULL) == SQLITE_OK);
  for (int i = 0; i < 5; ++i) {
    if (i == 0) assert(rf_noc_queue(&db, RF_MESS, "room", "chat", NULL));
    if (i == 1) {
      RFRoots roots={0};
      assert(rf_noc_roots(&noc,&db) && rf_store_roots(&db,&roots));
      assert(roots.count==2 && roots.selected==1 && !strcmp(roots.names[0],"Paid"));
      assert(roots.nroles==3 && !roots.priority && !roots.bound);
      roots.selected=0; roots.priority=2; roots.bound=2;
      assert(!strcmp(roots.roles[0].id,"paid") && !strcmp(roots.roles[1].id,"worker"));
      roots.roles[0].level=6; roots.roles[1].level=0;
      assert(rf_goal_save(&db,&roots));
      memset(&roots,0,sizeof roots);
      assert(rf_store_roots(&db,&roots) && roots.selected==0 && roots.priority==2 && roots.bound==2);
      assert(roots.roles[0].level==6 && roots.roles[1].level==0);
      roots.roles[1].level=6;
      assert(!rf_noc_queue_goal(&db,"goal",&roots));
      roots.roles[1].level=0;
      static char large[65538],restored[65537];
      memset(large,'x',65537);
      assert(rf_store_draft_set(&db,RF_FLOOR,"",large)==SQLITE_RANGE);
      assert(!rf_noc_queue_goal(&db,large,&roots));
      large[65536]=0; memcpy(large+3071,"雪",3); memcpy(large+65533,"雪",3);
      assert(rf_store_draft_set(&db,RF_FLOOR,"",large)==SQLITE_OK);
      assert(rf_store_draft_get(&db,RF_FLOOR,"",restored,sizeof restored)==SQLITE_OK && !strcmp(restored,large));
      assert(rf_store_draft_set(&db,RF_MESS,"room",large)==SQLITE_RANGE);
      assert(rf_noc_queue_goal(&db,large,&roots));
      assert(count("SELECT length(CAST(body AS BLOB)) FROM outbox")==65536);
      RFSend preview; size_t previews=0;
      assert(rf_store_outbox(&db,RF_FLOOR,"",&preview,1,&previews)==SQLITE_OK && previews==1);
      assert(strlen(preview.text)==3071); /* Preview ends before the split UTF-8 character. */
      assert(!count("SELECT count(*) FROM drafts WHERE module=2 AND thread=''"));
      assert(!count("SELECT count(*) FROM noc_goal_settings"));
      assert(sqlite3_exec(db.db,"DELETE FROM noc_roots",NULL,NULL,NULL)==SQLITE_OK);
    }
    if (i >= 2) {
      RFNocCompose action=i==2 ? RF_NOC_REPLY : i==3 ? RF_NOC_STEER : RF_NOC_PROMPT;
      assert(fixture_permission(&db,KEY,"request-test","agent-123",action));
      assert(rf_noc_queue_floor_action(&db,action,KEY,"request-test","agent-123","message"));
    }
    rf_store_close(&db);
    pid_t child = fork(); assert(child >= 0);
    if (!child) {
      assert(rf_store_open(&db, file) == SQLITE_OK);
      rf_noc_dispatch(&(RFNoc){.origin="crash"}, &db);
      _exit(1);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 73);
    assert(rf_store_open(&db, file) == SQLITE_OK && rf_noc_outbox_init(&db));
    assert(count("SELECT count(*) FROM noc_intents JOIN outbox USING(operation) WHERE state=1 AND payload IS NOT NULL") == 1);
    assert(sqlite3_exec(db.db, "UPDATE noc_intents SET checked=0", NULL, NULL, NULL) == SQLITE_OK);
    assert(rf_noc_dispatch(&(RFNoc){.origin="recover"}, &db));
    assert(count("SELECT state FROM outbox") == (i == 4 ? RF_UNKNOWN : RF_ACCEPTED));
    assert(sqlite3_exec(db.db, "UPDATE noc_intents SET checked=0", NULL, NULL, NULL) == SQLITE_OK);
    assert(!rf_noc_dispatch(&(RFNoc){.origin="recover"}, &db));
    assert(sqlite3_exec(db.db, "DELETE FROM noc_compose_actions; DELETE FROM noc_intents; DELETE FROM outbox", NULL, NULL, NULL) == SQLITE_OK);
  }
  RFArtworkOut art_out; char flat[RF_ART_SIZE];
  rf_artwork_init(&art_out, flat, sizeof flat);
  assert(!rf_artwork_add_emoji(&art_out, "emoji-abc", "emoji_a", 0));
  assert(rf_store_draft_set(&db, RF_MESS, "room", "[LINE emoji 1]") == SQLITE_OK);
  assert(rf_noc_queue_draft(&db, RF_MESS, "room", "", flat, "[LINE emoji 1]"));
  assert(!count("SELECT count(*) FROM drafts"));
  assert(sqlite3_exec(db.db, "DELETE FROM noc_intents; DELETE FROM outbox", NULL, NULL, NULL) == SQLITE_OK);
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
  assert(count("SELECT count(*) FROM sessions WHERE key='" KEY "' AND m_status='queued'")==1);
  assert(count("SELECT count(*) FROM floor_lines WHERE title='agent-002' AND detail LIKE '%queued%'")==1);
  assert(count("SELECT count(*) FROM chat_flags WHERE thread='room' AND event='$one' AND name='Ken'")==1);
  assert(count("SELECT count(*) FROM sessions WHERE key='" KEY "' AND deadline=1700864000 AND keep=0")==1);
  fail = 1;
  assert(rf_noc_backfill(&noc, &db, 101, &change));
  assert(change.module == RF_FLOOR && !strcmp(change.id, KEY));
  assert(count("SELECT count(*) FROM requests") == 1);
  assert(count("SELECT length(markdown) FROM documents WHERE module=2 AND slot=0") == 4000);
  assert(rf_noc_backfill(&noc, &db, 101, &change) && !change.id[0] && !change.more);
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
  assert(!change.more); /* The saved head wins over the peer’s next cursor. */
  assert(count("SELECT count(*) FROM entries WHERE module=1") == 3);
  int prior_calls = calls;
  char lines[14][128];
  assert(rf_noc_statistics(&noc, &db, KEY));
  assert(rf_noc_statistics_render(&db, KEY, lines, 14) >= 2 && !strcmp(lines[1], "Records: 42"));
  RFStatistics stats;
  assert(rf_noc_dashboard(&db, KEY, &stats));
  assert(stats.combined && stats.scope[1].records == 55 && stats.scope[0].activity[0].calls == 4);
  assert(stats.scope[0].tokens[0] == 210 && stats.scope[0].partial[0] && stats.scope[0].cost < 0);
  // @relation(RF-SWT-HELM-014, scope=range_start, role=Test)
  assert(sqlite3_exec(db.db,"WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<89) "
    "UPDATE noc_statistics SET body=(SELECT json_object('rollup',json_object("
    "'agents',json_group_array(json_object('id',printf('agent-%03d',i),'toolCalls',i,'toolErrors',i%2,'spanMs',i*1000)),"
    "'activity',json_object('delegations',json_group_array(json_object('title','Assignment','startMs',i))),"
    "'byTool',json_group_array(json_object('name',printf('tool-%d',i),'calls',i,'errors',0)),"
    "'baseline',json_object('value',0.0,'priced',9,'totalRecords',11))) FROM n)",NULL,NULL,NULL)==SQLITE_OK);
  RFStatistics large;
  assert(rf_noc_dashboard(&db,KEY,&large));
  assert(large.agents==89 && large.scope[1].spans==89 && large.scope[1].tools==89);
  assert(large.agent[88].errors==1 && large.agent[88].duration==89000 && large.agent[88].cost<0);
  assert(large.scope[1].tool[88].errors==0 && large.scope[1].tool[88].calls==89);
  assert(large.scope[1].baseline==0 && large.scope[1].priced==9 && large.scope[1].prices==11);
  rf_statistics_clear(&large);
  assert(!sqlite3_exec(db.db,"UPDATE noc_statistics SET body='{\"rollup\":{\"agents\":[{\"id\":\"agent-089\",\"toolCalls\":5300000000}],"
    "\"byTool\":[{\"name\":\"read\",\"calls\":5300000000},{\"name\":\"edit\",\"calls\":1.25}]}}'",NULL,NULL,NULL));
  assert(rf_noc_dashboard(&db,KEY,&large));
  assert(large.agent[0].badge==89 && large.agent[0].calls==5300000000LL);
  assert(large.scope[1].tool[0].calls==5300000000LL && large.scope[1].tool[0].errors<0);
  assert(large.scope[1].tool[1].calls<0);
  assert(large.scope[1].responses<0 && large.scope[1].records<0 && large.scope[1].compactions<0);
  rf_statistics_clear(&large);
  rf_statistics_clear(&stats);
  // @relation(RF-SWT-HELM-014, scope=range_end)
  assert(rf_noc_tier(&db, KEY) == 2);
  assert(rf_noc_change_tier(&noc, &db, KEY, 4));
  assert(count("SELECT count(*) FROM entries WHERE module=2") == 1);
  assert(count("SELECT count(*) FROM entries WHERE card='thinking' AND occurred_ms=1767225600123") == 1);
  assert(!sqlite3_exec(db.db,"INSERT OR REPLACE INTO sessions(key,m_request,m_run,is_root,modified,title) VALUES"
    "('" KEY "','job','run',1,1,'Lead'),('member','job','run',0,1,'Member'),('old','job','other',0,1,'Old');"
    "INSERT OR REPLACE INTO noc_history_jobs(module,id,stamp,due) VALUES(2,'member',1,-1),(2,'old',1,-1);"
    "INSERT OR REPLACE INTO floor_lines(owner,section,n,title,detail,action,value,target) VALUES"
    "('" KEY "',9,1,'Member','',1,0,'member')",NULL,NULL,NULL));
  assert(rf_noc_schedule_group(&db,KEY));
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE id='member' AND due=0")==1);
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE id='old' AND due=-1")==1);
  assert(!sqlite3_exec(db.db,"UPDATE noc_history_jobs SET due=-1 WHERE id='member';"
    "INSERT INTO noc_transcripts VALUES('member','same-tier',0,4);"
    "INSERT INTO floor_view VALUES('member',0,1,1,0,0)",NULL,NULL,NULL));
  assert(rf_noc_schedule_group(&db,KEY));
  /* A fully loaded child may have its own tier and errors. No repeated fetches. */
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE id='member' AND due=-1")==1);
  /* A child's cached links cannot authorize work after its parent left
   * the current branch. Relinking the parent should wake the subtree. */
  assert(!sqlite3_exec(db.db,"INSERT INTO sessions(key,m_request,m_run,m_parent,is_root,modified,title) "
    "VALUES('nested','job','run','member',0,1,'Nested');"
    "INSERT INTO noc_history_jobs(module,id,stamp,due) VALUES(2,'nested',1,-1);"
    "INSERT INTO floor_lines VALUES('member',9,1,'Nested','',1,0,'nested');"
    "DELETE FROM floor_lines WHERE target='member'",NULL,NULL,NULL));
  assert(rf_noc_schedule_group(&db,KEY));
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE id='nested' AND due=-1")==1);
  assert(!sqlite3_exec(db.db,"INSERT INTO floor_lines VALUES('" KEY "',9,1,'Member','',1,0,'member')",NULL,NULL,NULL));
  assert(rf_noc_schedule_group(&db,KEY));
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE id='nested' AND due=0")==1);
  assert(!sqlite3_exec(db.db,"DELETE FROM floor_view WHERE id='member'; DELETE FROM noc_transcripts WHERE id='member';"
    "DELETE FROM noc_history_jobs WHERE id IN ('old','member','nested');DELETE FROM sessions WHERE m_request='job'",NULL,NULL,NULL));
  assert(!rf_noc_change_tier(&noc, &db, KEY, 3));
  assert(rf_noc_tier(&db, KEY) == 4 && rf_noc_refresh_head(&noc, &db, RF_FLOOR, KEY));
  calls = prior_calls;
  // @relation(RF-SWT-HELM-015, scope=range_start, role=Test)
  assert(!sqlite3_exec(db.db,"INSERT OR REPLACE INTO noc_statistics VALUES('" KEY "','private');"
    "INSERT INTO reading VALUES(2,'" KEY "','old',0);"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('expired',2,'" KEY "','private',1,0);"
    "INSERT INTO noc_intents(operation,provider,account) VALUES('expired','','');"
    "CREATE TRIGGER reject_retirement BEFORE DELETE ON noc_statistics BEGIN SELECT raise(ABORT,'interrupted'); END;",NULL,NULL,NULL));
  removed = 1;
  assert(!rf_noc_floor(&noc,&db));
  assert(count("SELECT count(*) FROM entries WHERE module=2")==1);
  /* A failed list refresh cannot authorize a queued reply to the old target. */
  assert(!rf_noc_dispatch_current(&noc,&db,NULL,NULL,0,0));
  assert(count("SELECT count(*) FROM outbox WHERE operation='expired' AND state=0")==1);
  assert(!sqlite3_exec(db.db,"DROP TRIGGER reject_retirement",NULL,NULL,NULL));
  assert(rf_noc_floor(&noc, &db));
  assert(!count("SELECT count(*) FROM sessions WHERE key='" KEY "'"));
  assert(!count("SELECT count(*) FROM noc_statistics"));
  assert(!count("SELECT count(*) FROM reading WHERE module=2"));
  assert(!count("SELECT count(*) FROM outbox WHERE operation='expired'"));
  assert(!count("SELECT count(*) FROM noc_intents WHERE operation='expired'"));
  assert(!rf_noc_statistics(&noc,&db,KEY)); /* A late reply cannot refill a removed session. */
  assert(!sqlite3_exec(db.db,"INSERT INTO sessions(key,title,modified) VALUES('old','Old',1);"
    "INSERT INTO noc_statistics VALUES('old','stats');INSERT INTO floor_live VALUES('request-old','run',0,0,1);"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('submitted',2,'','private',1,3);"
    "INSERT INTO noc_intents(operation,provider,account,receipt) VALUES('submitted','','','{\"requestId\":\"request-old\"}');",NULL,NULL,NULL));
  removed=4;
  assert(!rf_noc_floor(&noc,&db));
  removed=2;
  assert(!rf_noc_floor(&noc,&db));
  assert(count("SELECT count(*) FROM noc_statistics")==1);
  removed=3;
  assert(rf_noc_floor(&noc,&db));
  assert(!count("SELECT count(*) FROM noc_statistics"));
  assert(!count("SELECT count(*) FROM floor_live"));
  assert(!count("SELECT count(*) FROM outbox WHERE operation='submitted'"));
  // @relation(RF-SWT-HELM-015, scope=range_end)
  assert(count("SELECT count(*) FROM entries WHERE module=2") == 0);
  assert(count("SELECT count(*) FROM requests") == 0);
  assert(count("SELECT count(*) FROM noc_history_jobs WHERE module=2") == 0);
  assert(!rf_noc_backfill(&noc, &db, 203, &change) && calls == 5);
  empty = 1;
  assert(rf_noc_poll(&noc, &db, RF_MESS, "") == RF_STALE && count("SELECT count(*) FROM entries") == 3);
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
  for (int i = 1; i <= 137; ++i) {
    assert(rf_noc_backfill(&noc, &db, 206, &change) && long_page == i + 1);
    assert(change.more==(i<137) && !strcmp(change.id,"deep"));
    if (i == 68) {
      rf_store_close(&db);
      assert(rf_store_open(&db, file) == SQLITE_OK && rf_noc_outbox_init(&db));
    }
  }
  assert(!rf_noc_backfill(&noc, &db, 207, &change));
  assert(count("SELECT count(*) FROM entries WHERE thread='deep'") == 4096);
  assert(count("SELECT count(*) FROM documents WHERE module=1 AND owner='deep' AND slot=-1 AND state=1")==4096);
  rf_store_close(&db); unlink(file);
  puts("backfill-test ok");
}
