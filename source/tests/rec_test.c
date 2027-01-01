#include "noc_outbox.h"
#include "podcast.h"
#include <assert.h>
#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define SRC "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define ITEM "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define REF "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define EPOCH "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:"
#define NEXT_EPOCH "aaaaaaaa-bbbb-cccc-dddd-111111111111:"
#define ENTRY "{\"type\":\"item\",\"id\":\"" ITEM "\",\"source\":\"" SRC "\",\"ref\":\"" REF "\",\"title\":\"日本\",\"kind\":\"full\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"bytes\":7,\"revision\":\"40a760a7f805ae55dcd81a13a75e0c46d01949cc83f92c3d11711031b69cbae1\",\"assets\":[]},\"received\":100,\"read\":false}"
#define ITEM2 "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define ITEM3 "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
#define FOLDER "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
#define AUDIO "1111111111111111111111111111111111111111111111111111111111111111"
#define POD_SOURCE "{\"type\":\"source\",\"id\":\"" SRC "\",\"active\":true,\"newsActive\":false,\"newsKnown\":false,\"title\":\"News\",\"folders\":[],\"podcastActive\":true,\"podcastKnown\":true,\"podcastTitle\":\"Podcasts\",\"podcastFolders\":[{\"id\":\"" FOLDER "\",\"title\":\"Podcasts folder\",\"parent\":\"\"}]}"
#define CONFIG(V) "{\"type\":\"config\",\"status\":\"ready\",\"newsStatus\":\"setup\",\"podcastStatus\":\"ready\",\"queueVersion\":" V "}"
#define POD_ITEM(ID, POS, ORD, READ, DONE) "{\"type\":\"item\",\"id\":\"" ID "\",\"source\":\"" SRC "\",\"ref\":\"" REF "\",\"title\":\"Episode\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"unavailable\"},\"received\":100,\"read\":" READ ",\"audioRef\":\"" AUDIO "\",\"audioMime\":\"audio/mpeg\",\"audioBytes\":123,\"durationMs\":900,\"artwork\":\"" REF "\",\"season\":1,\"episode\":2,\"readAt\":11,\"expiresAt\":22,\"eligible\":true,\"positionMs\":" POS ",\"listenedAt\":5,\"completedAt\":" DONE ",\"queueIndex\":" ORD "}"
#define PAGE(N, SNAPSHOT, MORE, ROWS) "{\"snapshot\":" SNAPSHOT ",\"reset\":false,\"more\":" MORE ",\"cursor\":\"" EPOCH N "\",\"rows\":[" ROWS "]}"
static const char *reply, *sync_path, *post_action, *post_fields;
static int posts, lookups, sync_status=200, post_status, receipt_status=200, ack_version=7;
static char receipt[512], sent[512];
int rf_noc_request(const RFNoc *n,const char *path,const char *body,RFResponse *r)
{
  (void)n; assert(!body && !strncmp(path,"/api/rec/",9));
  if (strstr(path,"bodies?")) assert(strstr(path,"format=doc-v1"));
  const char *result=reply;
  int status=sync_status;
  if (strstr(path,"receipt?")) {
    ++lookups; result=receipt; status=receipt_status;
  } else if (sync_path) assert(!strcmp(path,sync_path));
  if (!status) return 0;
  *r=(RFResponse){status,strdup(result),strlen(result)};
  return 1;
}
static void podcast_receipt(const char *cursor,const char *action,int version)
{
  cJSON *json=cJSON_Parse(sent);
  assert(json);
  const char *op=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json,"operationId"));
  const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json,"id"));
  assert(op && id);
  snprintf(receipt,sizeof receipt,
    "{\"accepted\":true,\"operationId\":\"%s\",\"id\":\"%s\",\"action\":\"%s\",\"cursor\":\"%s\",\"queueVersion\":%d}",
    op,id,action,cursor,version);
  cJSON_Delete(json);
}

int rf_noc_request_kind(const RFNoc *n,const char *path,const char *kind,const char *body,RFResponse *r)
{
  (void)n; ++posts;
  if (!post_action) {
    assert(!strcmp(kind,"rec-read") && !strcmp(path,"/api/rec/read"));
    assert(strstr(body,"\"read\":true"));
    snprintf(receipt,sizeof receipt,"%.*s,\"accepted\":true,\"cursor\":\"" EPOCH "3\"}",(int)strlen(body)-1,body);
    return 0;
  }
  assert(!strcmp(kind,"rec-podcast") && !strcmp(path,"/api/rec/podcast"));
  char field[64];
  snprintf(field,sizeof field,"\"action\":\"%s\"",post_action);
  assert(strstr(body,field) && (!post_fields || strstr(body,post_fields)));
  assert(strlen(body)<sizeof sent);
  strcpy(sent,body);
  if (!post_status) return 0;
  podcast_receipt(EPOCH "10",post_action,ack_version);
  *r=(RFResponse){post_status,strdup(receipt),strlen(receipt)};
  return 1;
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }
static int scalar(RFStore *db,const char *sql)
{
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(db->db,sql,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW);
  int n=sqlite3_column_int(s,0); sqlite3_finalize(s); return n;
}
static void exec(RFStore *db,const char *query)
{
  assert(sqlite3_exec(db->db,query,NULL,NULL,NULL)==SQLITE_OK);
}
// @relation(RF-SWT-REC-005, scope=line, role=Test)
static void news(void)
{
  RFStore db; RFNoc n={0}; char cursor[RF_CURSOR_SIZE];
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  reply="{\"snapshot\":true,\"reset\":false,\"more\":false,\"cursor\":\"" EPOCH "2\",\"rows\":[{\"type\":\"source\",\"id\":\"" SRC "\",\"active\":true,\"title\":\"News\",\"folders\":[]}," ENTRY "]}";
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT count(*) FROM rec_visible")==1);
  reply="{\"bodies\":[{\"ref\":\"" REF "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"40a760a7f805ae55dcd81a13a75e0c46d01949cc83f92c3d11711031b69cbae1\",\"bytes\":7,\"offset\":0,\"nextOffset\":null,\"markdown\":\"# Story\",\"assets\":[]}}]}";
  assert(rf_rec_step(&n,&db,0,ITEM)==1 && scalar(&db,"SELECT count(*) FROM rec_bodies")==1);
  assert(rf_rec_queue(&db,ITEM,1,0));
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);
  assert(rf_noc_dispatch(&n,&db) && posts==1);
  assert(scalar(&db,"SELECT state FROM outbox")==RF_UNKNOWN);
  assert(sqlite3_exec(db.db,"UPDATE noc_intents SET checked=0",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_noc_dispatch(&n,&db) && posts==1 && lookups==1 && scalar(&db,"SELECT state FROM outbox")==RF_ACCEPTED);
  reply="{\"snapshot\":true,\"reset\":true,\"more\":true,\"cursor\":\"" EPOCH "1:4\",\"rows\":[" ENTRY "]}";
  assert(rf_rec_step(&n,&db,1,"")==2);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);
  reply="{\"snapshot\":true,\"more\":false,\"reset\":false,\"cursor\":\"" EPOCH "4\",\"rows\":[{}]}";
  assert(rf_rec_step(&n,&db,1,"")<0);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,EPOCH "2"));
  reply="{\"snapshot\":true,\"more\":false,\"reset\":false,\"cursor\":\"" EPOCH "4\",\"rows\":[{\"type\":\"source\",\"id\":\"" SRC "\",\"title\":\"News\",\"folders\":[],\"active\":true}]}";
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==0);
  /* A reset or a change to read state must not fetch the same ref again. */
  assert(rf_rec_step(&n,&db,0,ITEM)==0 && scalar(&db,"SELECT count(*) FROM rec_bodies")==1);
  assert(!rf_rec_queue(&db,SRC,1,EPOCH "2"));
  assert(rf_rec_queue(&db,SRC,1,EPOCH "4") && scalar(&db,"SELECT seen FROM rec_visible")==1);
  assert(rf_rec_queue(&db,SRC,0,EPOCH "4") && !scalar(&db,"SELECT seen FROM rec_visible"));
  assert(!scalar(&db,"SELECT seen FROM rec_list_keys"));
  assert(rf_rec_queue(&db,"news-all",1,EPOCH "4") && scalar(&db,"SELECT seen FROM rec_list_keys"));
  assert(!rf_rec_queue(&db,"podcast-all",0,EPOCH "4"));
  assert(rf_rec_queue(&db,ITEM,0,NULL) && scalar(&db,"SELECT seen FROM rec_visible")==0);
  rf_store_close(&db);
}

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
static void podcast_rejection(void)
{
  RFNoc n={0};
  RFStore db={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  reply=PAGE("1","true","false",CONFIG("7") "," POD_SOURCE "," POD_ITEM(ITEM,"0","0","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  sync_status=0;
  assert(rf_rec_step(&n,&db,1,"")!=RF_UNAUTHORIZED);
  assert(rf_podcast_queue(&db,ITEM,"complete",0,0,NULL));
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);

  sync_status=401;
  assert(rf_rec_step(&n,&db,1,"")==RF_UNAUTHORIZED);
  assert(scalar(&db,"SELECT count(*) FROM rec_visible")==1);
  assert(scalar(&db,"SELECT state FROM outbox")==RF_QUEUED);
  posts=0; post_action="complete"; post_fields=NULL; post_status=401;
  assert(rf_noc_dispatch(&n,&db) && posts==1);
  assert(scalar(&db,"SELECT state FROM outbox")==RF_FAILED);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==0);
  sync_status=200;
  rf_store_close(&db);
}

static int deny_backfill(void *context,int action,const char *table,const char *column,
                         const char *database,const char *trigger)
{
  (void)context; (void)column; (void)database; (void)trigger;
  return action==SQLITE_INSERT && !strcmp(table,"rec_list_keys") ? SQLITE_DENY : SQLITE_OK;
}

static void podcast_projection(void)
{
  RFStore db; RFNoc n={0}; char cursor[RF_CURSOR_SIZE];
  char file[]=".rec-migration-test-XXXXXX";
  int fd=mkstemp(file);
  assert(fd>=0 && !close(fd));
  assert(rf_store_open(&db,file)==SQLITE_OK);
  assert(rf_store_cursor_set(&db,RF_REC,EPOCH "2")==SQLITE_OK);
  exec(&db,"CREATE TABLE rec_state(stage INTEGER PRIMARY KEY,status TEXT,next TEXT);"
    "CREATE TABLE rec_sources(stage INTEGER,id TEXT,title TEXT,active INTEGER,failed INTEGER,success INTEGER,PRIMARY KEY(stage,id));"
    "INSERT INTO rec_state VALUES(0,'ready',NULL),(1,'ready','" EPOCH "2:3');"
    "INSERT INTO rec_sources VALUES(0,'" SRC "','Old news',1,0,0);"
    "CREATE TABLE rec_items(stage INTEGER,id TEXT,source TEXT,stamp INTEGER,title TEXT,author TEXT,"
    "url TEXT,summary TEXT,kind TEXT,ref TEXT,read INTEGER,PRIMARY KEY(stage,id));"
    "INSERT INTO rec_items VALUES(0,'" ITEM "','" SRC "',100,'Old title','','','','full','ref',0),"
    "(1,'" ITEM2 "','" SRC "',100,'Staged title','','','','full','ref',0);"
    "CREATE TABLE rec_pending(id TEXT,op TEXT,desired INTEGER,until TEXT,PRIMARY KEY(id,op));"
    "INSERT INTO rec_pending VALUES('" ITEM "','older',0,NULL),('" ITEM "','newer',1,NULL)");
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK);
  assert(!sqlite3_set_authorizer(db.db,deny_backfill,NULL));
  assert(rf_rec_init(&db)==SQLITE_AUTH && sqlite3_get_autocommit(db.db));
  assert(!sqlite3_set_authorizer(db.db,NULL,NULL));
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK);
  assert(!scalar(&db,"SELECT count(*) FROM sqlite_master WHERE name LIKE 'rec_list_%'"));
  assert(scalar(&db,"SELECT count(*) FROM rec_items")==2);
  assert(scalar(&db,"SELECT count(*) FROM rec_pending")==2);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,EPOCH "2"));
  assert(rf_rec_init(&db)==SQLITE_OK);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_rec_init(&db)==SQLITE_OK);
  assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id='" ITEM "'")==1);
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals WHERE seen=1")==1);
  assert(scalar(&db,"SELECT count(*) FROM rec_list_keys")==1);
  /* Upgrade a pre-head projection without rebuilding the archive. */
  exec(&db,"DROP TABLE IF EXISTS rec_list_heads; DELETE FROM rec_list_schema WHERE singleton=5");
  assert(rf_rec_init(&db)==SQLITE_OK);
  assert(scalar(&db,"SELECT count(*) FROM rec_list_heads WHERE id='" ITEM "'")==1);
  exec(&db,"SAVEPOINT heads; UPDATE rec_items SET stamp=42 WHERE stage=0;"
    "INSERT INTO rec_items SELECT 0,'aaa',source,42,'','','','','full','',0 FROM rec_list_keys;"
    "INSERT INTO rec_items SELECT 0,'legacy',source,NULL,'','','','','full','',0 FROM rec_list_heads;");
  assert(scalar(&db,"SELECT count(*) FROM rec_list_heads WHERE id='legacy' AND date_key IS NULL")==1);
  exec(&db,"DELETE FROM rec_items WHERE id='legacy'");
  assert(scalar(&db,"SELECT count(*) FROM rec_list_heads WHERE id='aaa' AND date_key=-42")==1);
  exec(&db,"UPDATE rec_items SET source='other' WHERE id='aaa'");
  assert(scalar(&db,"SELECT count(*) FROM rec_list_heads")==2);
  exec(&db,"DELETE FROM rec_items WHERE id='aaa'; UPDATE rec_items SET stamp=34 WHERE stage=0");
  assert(scalar(&db,"SELECT count(*) FROM rec_list_heads")==1);
  assert(scalar(&db,"SELECT date_key FROM rec_list_heads")==-34);
  exec(&db,"ROLLBACK TO heads; RELEASE heads");
  /* An old staging cursor cannot skip the new snapshot; current data survives. */
  sync_path="/api/rec/sync?format=doc-v1";
  reply=PAGE("6:1","true","true",CONFIG("7") "," POD_SOURCE);
  assert(rf_rec_step(&n,&db,1,"")==2);
  assert(scalar(&db,"SELECT active FROM rec_sources WHERE stage=0")==1);
  /* An already-indexed cache installs the new trigger bodies in place,
   * without rebuilding keys or discarding its continuation/overlays. */
  exec(&db,"DELETE FROM rec_list_schema WHERE singleton=4;DROP TRIGGER rec_pending_list_delete;"
    "CREATE TRIGGER rec_pending_list_delete AFTER DELETE ON rec_pending BEGIN SELECT raise(ABORT,'old trigger');END;");
  assert(!sqlite3_set_authorizer(db.db,deny_backfill,NULL));
  assert(rf_rec_init(&db)==SQLITE_OK);
  assert(!sqlite3_set_authorizer(db.db,NULL,NULL));
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals WHERE seen=1")==1);
  sync_path="/api/rec/sync?format=doc-v1&cursor=" EPOCH "6:1";
  reply=PAGE("6","true","false",POD_ITEM(ITEM,"20.5","1","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==-1);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,EPOCH "2"));
  assert(scalar(&db,"SELECT active FROM rec_sources WHERE stage=0")==1);
  reply=PAGE("6","true","false",POD_ITEM(ITEM,"20","1","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT active FROM rec_visible")==0);
  assert(scalar(&db,"SELECT status='setup' FROM rec_state WHERE stage=0")==1);
  assert(scalar(&db,"SELECT status='ready' AND version=7 FROM rec_pod_state WHERE stage=0")==1);
  assert(scalar(&db,"SELECT active=1 AND known=1 AND title='Podcasts' FROM rec_shows WHERE stage=0")==1);
  assert(scalar(&db,"SELECT count(*) FROM rec_news_known")==0);
  assert(scalar(&db,"SELECT id='" FOLDER "' FROM rec_show_folders WHERE stage=0")==1);
  assert(scalar(&db,"SELECT ref='" AUDIO "' AND mime='audio/mpeg' AND bytes=123 AND duration=900 "
    "AND artwork='" REF "' AND season=1 AND episode=2 AND read_at=11 AND expires=22 AND eligible=1 "
    "AND position=20 AND listened=5 AND completed=0 AND ordinal=1 FROM rec_podcasts WHERE stage=0")==1);
  assert(scalar(&db,"SELECT count(*) FROM noc_assets WHERE room='" ITEM "' AND event='podart:" REF "' AND part=-1 AND due=0")==1);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);
  assert(scalar(&db,"SELECT seen=1 AND history=5 FROM rec_list_keys")==1);
  exec(&db,"DELETE FROM rec_pending WHERE op='newer'");
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals WHERE seen=0 AND listened=1")==1);
  sync_path="/api/rec/sync?format=doc-v1&cursor=" EPOCH "6";
  reply=PAGE("6","false","false","");
  assert(rf_rec_step(&n,&db,1,"")==0);
  sync_path=NULL;
  rf_store_close(&db);
  assert(!unlink(file));
}

static void replace_keeps_projection_and_buckets_in_sync(void)
{
  for (int recursive=0;recursive<=1;++recursive) {
    RFStore db; RFNoc n={0};
    assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
    exec(&db,recursive ? "PRAGMA recursive_triggers=ON" : "PRAGMA recursive_triggers=OFF");
    reply=PAGE("6","true","false",CONFIG("7") "," POD_SOURCE "," POD_ITEM(ITEM,"0","1","false","0")
      "," POD_ITEM(ITEM2,"0","0","false","0"));
    assert(rf_rec_step(&n,&db,1,"")==1);
    if (!recursive) {
      int before=sqlite3_total_changes(db.db);
      exec(&db,"INSERT OR REPLACE INTO rec_items SELECT stage,id,source,stamp,'New title',author,"
        "url,summary,kind,ref,read FROM rec_items WHERE id='" ITEM "'");
      /* A payload-only sync replacement must not rewrite list keys or buckets. */
      assert(sqlite3_total_changes(db.db)==before+1);
    }
    exec(&db,"INSERT INTO rec_pending VALUES('" ITEM "','first',0,NULL),('" ITEM "','second',1,NULL);"
      "INSERT OR REPLACE INTO rec_pending VALUES('" ITEM "','first',0,NULL)");
    assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id='" ITEM "'")==0);
    exec(&db,"INSERT OR REPLACE INTO rec_pending VALUES('" ITEM "','first',1,NULL);"
      "INSERT OR REPLACE INTO rec_podcasts SELECT stage,id,ref,mime,bytes,900000,artwork,season,"
      "episode,read_at,expires,eligible,120000,listened,completed,ordinal FROM rec_podcasts WHERE id='" ITEM "'");
    assert(scalar(&db,"SELECT n FROM rec_list_totals WHERE seen=1 AND progress=1")==1);
    exec(&db,"DELETE FROM rec_podcasts WHERE id='" ITEM2 "';"
      "UPDATE rec_podcasts SET id='" ITEM2 "' WHERE id='" ITEM "'");
    assert(scalar(&db,"SELECT count(*) FROM rec_list_keys")==2);
    assert(scalar(&db,"SELECT seen=1 AND progress=0 AND history=0 FROM rec_list_keys WHERE id='" ITEM "'")==1);
    exec(&db,"DELETE FROM rec_pending WHERE id='" ITEM "'");
    assert(scalar(&db,"SELECT seen=0 AND progress=0 AND history=0 FROM rec_list_keys WHERE id='" ITEM "'")==1);
    assert(scalar(&db,"SELECT n FROM rec_list_totals WHERE seen=0 AND progress=1")==1);
    assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals")==2);
    /* SQLite may allocate a smaller rowid if an imported overlay sits at
     * the maximum. Admission still must follow the stored precedence. */
    exec(&db,"INSERT INTO rec_pending(rowid,id,op,desired) VALUES(9223372036854775807,'" ITEM "','max-rowid',0)");
    assert(rf_rec_queue(&db,FOLDER,1,EPOCH "6"));
    assert(scalar(&db,"SELECT seen FROM rec_visible WHERE id='" ITEM "'")==0);
    assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id='" ITEM "'")==0);
    assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id='" ITEM2 "'")==1);
    rf_store_close(&db);
  }
}

static void check_legacy_upgrade_data(RFStore *db)
{
  char cursor[RF_CURSOR_SIZE];
  assert(rf_store_cursor_get(db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,EPOCH "70"));
  assert(scalar(db,"SELECT count(*) FROM rec_items WHERE stage=0")==50000);
  assert(scalar(db,"SELECT count(*) FROM rec_items WHERE stage=1 AND title='staged'")==1);
  assert(scalar(db,"SELECT count(*) FROM rec_state WHERE stage=1 AND next='" EPOCH "90:2'")==1);
  assert(scalar(db,"SELECT count(*) FROM rec_pending WHERE op='legacy' AND desired=1")==1);
  assert(scalar(db,"SELECT count(*) FROM rec_bodies WHERE ref='body-ref' AND body='Cached story'")==1);
  assert(scalar(db,"SELECT count(*) FROM outbox JOIN noc_intents USING(operation) WHERE operation='legacy' "
    "AND module=3 AND state=0 AND body='" EPOCH "70' AND payload='{\"id\":\"kept\"}'")==1);
  assert(scalar(db,"SELECT count(*) FROM threads WHERE module=2 AND id='floor' AND title='Cached run'")==1);
}

static void upgrade_retry_after_full(void)
{
  RFStore db; char file[]=".rec-full-test-XXXXXX", cap[64];
  int fd=mkstemp(file);
  assert(fd>=0 && !close(fd));
  assert(rf_store_open(&db,file)==SQLITE_OK);
  exec(&db,"BEGIN;"
    "CREATE TABLE rec_items(stage INTEGER,id TEXT,source TEXT,stamp INTEGER,title TEXT,author TEXT,"
    "url TEXT,summary TEXT,kind TEXT,ref TEXT,read INTEGER,PRIMARY KEY(stage,id));"
    "CREATE INDEX rec_ref ON rec_items(stage,ref);"
    "CREATE INDEX rec_order ON rec_items(stage,stamp DESC,id);"
    "CREATE INDEX rec_source ON rec_items(stage,source,stamp DESC,id);"
    "CREATE TABLE rec_pending(id TEXT,op TEXT,desired INTEGER,until TEXT,PRIMARY KEY(id,op));"
    "CREATE TABLE rec_state(stage INTEGER PRIMARY KEY,status TEXT,next TEXT);"
    "CREATE TABLE rec_bodies(ref TEXT PRIMARY KEY,body TEXT,bytes INTEGER);"
    "CREATE TABLE rec_pod_schema(singleton INTEGER PRIMARY KEY,ready INTEGER NOT NULL);"
    "INSERT INTO rec_pod_schema VALUES(1,1);"
    "CREATE TABLE noc_intents(operation TEXT PRIMARY KEY,provider TEXT NOT NULL,"
    "account TEXT NOT NULL,payload TEXT,receipt TEXT,checked INTEGER NOT NULL DEFAULT 0);"
    "WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<50000) "
    "INSERT INTO rec_items SELECT 0,printf('%064x',i),'" SRC "',100+i/4,'legacy','','','','full','body-ref',0 FROM seq;"
    "INSERT INTO rec_items VALUES(1,'" ITEM "','" SRC "',100,'staged','','','','full','staged-ref',0);"
    "INSERT INTO rec_pending VALUES(printf('%064x',1),'legacy',1,NULL);"
    "INSERT INTO rec_state VALUES(0,'ready',NULL),(1,'setup','" EPOCH "90:2');"
    "INSERT INTO rec_bodies VALUES('body-ref','Cached story',12);"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('legacy',3,'" SRC "','" EPOCH "70',123,0);"
    "INSERT INTO noc_intents(operation,provider,account,payload) VALUES('legacy','','','{\"id\":\"kept\"}');"
    "INSERT INTO threads(module,id,time,title) VALUES(2,'floor',123,'Cached run');"
    "COMMIT;");
  assert(rf_store_cursor_set(&db,RF_REC,EPOCH "70")==SQLITE_OK);
  int limit=scalar(&db,"PRAGMA page_count")+512;
  snprintf(cap,sizeof cap,"PRAGMA max_page_count=%d",limit);
  assert(scalar(&db,cap)==limit);
  assert(rf_noc_outbox_upgrade(&db)==SQLITE_FULL && sqlite3_get_autocommit(db.db));
  assert(!scalar(&db,"SELECT count(*) FROM sqlite_master WHERE name LIKE 'rec_list_%'"));
  check_legacy_upgrade_data(&db);
  assert(scalar(&db,"SELECT quick_check='ok' FROM pragma_quick_check"));

  /* Retry on the very same connection, then verify the published data from a
   * new one. No cache re-seeding or outbox repair is allowed on either path. */
  assert(scalar(&db,"PRAGMA max_page_count=1000000")==1000000);
  assert(rf_noc_outbox_upgrade(&db)==SQLITE_OK);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK);
  assert(rf_noc_outbox_upgrade(&db)==SQLITE_OK);
  check_legacy_upgrade_data(&db);
  assert(scalar(&db,"SELECT count(*) FROM rec_list_keys")==50000);
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals")==50000);
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals WHERE seen=1")==1);
  assert(scalar(&db,"SELECT count(*) FROM rec_list_schema WHERE singleton=1")==1);
  assert(scalar(&db,"SELECT quick_check='ok' FROM pragma_quick_check"));
  rf_store_close(&db);
  assert(!unlink(file));
}

static int ordinal(RFStore *db,const char *id)
{
  char query[160];
  snprintf(query,sizeof query,"SELECT ordinal FROM rec_podcasts WHERE stage=0 AND id='%s'",id);
  return scalar(db,query);
}

static void podcast_outbox(void)
{
  RFStore db; RFNoc n={0};
  char file[]=".rec-podcast-test-XXXXXX";
  int fd=mkstemp(file);
  assert(fd>=0 && close(fd)==0);
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  reply=PAGE("6","true","false",CONFIG("7") "," POD_SOURCE "," POD_ITEM(ITEM,"650","1","false","0") ","
    POD_ITEM(ITEM2,"0","2","false","0") "," POD_ITEM(ITEM3,"0","0","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(!rf_podcast_queue(&db,ITEM,"move",0,6,ITEM2));
  assert(!rf_podcast_queue(&db,ITEM,"move",0,7,ITEM3));
  assert(!rf_podcast_queue(&db,ITEM,"checkpoint",-1,0,NULL));
  assert(scalar(&db,"SELECT count(*) FROM outbox")==0);
  assert(rf_podcast_queue(&db,ITEM,"move",0,7,""));
  assert(ordinal(&db,ITEM2)==1 && ordinal(&db,ITEM)==2);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  assert(ordinal(&db,ITEM2)==1 && ordinal(&db,ITEM)==2);
  posts=lookups=0; post_action="move"; post_fields="\"beforeId\":\"\""; post_status=409;
  assert(rf_noc_dispatch(&n,&db) && posts==1 && lookups==0);
  assert(strstr(sent,"\"queueVersion\":7"));
  assert(scalar(&db,"SELECT state FROM outbox")==RF_FAILED);
  assert(ordinal(&db,ITEM)==1 && ordinal(&db,ITEM2)==2);

  assert(rf_podcast_queue(&db,ITEM,"checkpoint",250,0,NULL));
  assert(rf_podcast_queue(&db,ITEM,"complete",0,0,NULL));
  assert(ordinal(&db,ITEM)==0 && ordinal(&db,ITEM2)==1);
  assert(scalar(&db,"SELECT seen FROM rec_visible WHERE id='" ITEM "'")==1);
  assert(scalar(&db,"SELECT position FROM rec_podcasts WHERE id='" ITEM "'")==650);
  post_action="checkpoint"; post_fields="\"positionMs\":250"; post_status=0;
  assert(rf_noc_dispatch(&n,&db) && posts==2);
  char original[sizeof sent];
  strcpy(original,sent);
  assert(!strstr(sent,"queueVersion"));
  exec(&db,"UPDATE noc_intents SET checked=0");
  receipt_status=503;
  assert(rf_noc_dispatch(&n,&db) && posts==2 && lookups==1);
  exec(&db,"UPDATE noc_intents SET checked=0");
  receipt_status=404; post_status=200;
  assert(rf_noc_dispatch(&n,&db) && posts==3 && lookups==2 && !strcmp(original,sent));
  post_action="complete"; post_fields=NULL; post_status=0;
  assert(rf_noc_dispatch(&n,&db) && posts==4);
  assert(!strstr(sent,"positionMs") && !strstr(sent,"queueVersion"));
  podcast_receipt(EPOCH "12","complete",8);
  /* The commit, then a newer remote unread/checkpoint arrive before receipt lookup. */
  reply=PAGE("13","false","false",CONFIG("8") "," POD_ITEM(ITEM,"80","0","false","10") ","
    POD_ITEM(ITEM2,"0","1","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT seen FROM rec_visible WHERE id='" ITEM "'")==1);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  exec(&db,"UPDATE noc_intents SET checked=0");
  receipt_status=200;
  podcast_receipt(EPOCH "12","checkpoint",8);
  assert(rf_noc_dispatch(&n,&db) && posts==4 && lookups==3);
  assert(scalar(&db,"SELECT state FROM outbox WHERE body='complete'")==RF_UNKNOWN);
  assert(scalar(&db,"SELECT seen FROM rec_visible WHERE id='" ITEM "'")==1);
  exec(&db,"UPDATE noc_intents SET checked=0");
  podcast_receipt(EPOCH "12","complete",8);
  assert(rf_noc_dispatch(&n,&db) && posts==4 && lookups==4);
  assert(scalar(&db,"SELECT count(*) FROM outbox WHERE state=3")==2);
  assert(scalar(&db,"SELECT seen FROM rec_visible WHERE id='" ITEM "'")==0);
  assert(scalar(&db,"SELECT position FROM rec_podcasts WHERE id='" ITEM "'")==80);
  assert(rf_rec_queue(&db,FOLDER,1,EPOCH "13"));
  assert(scalar(&db,"SELECT count(*) FROM rec_visible WHERE seen=1")==3);
  assert(scalar(&db,"SELECT sum(n) FROM rec_list_totals WHERE seen=1")==3);
  assert(scalar(&db,"SELECT position FROM rec_podcasts WHERE id='" ITEM "'")==80);
  rf_store_close(&db); assert(unlink(file)==0);
}
static void podcast_queue_and_epoch(void)
{
  RFStore db; RFNoc n={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  reply=PAGE("6","true","false",CONFIG("7") "," POD_SOURCE "," POD_ITEM(ITEM,"0","1","false","0") ","
    POD_ITEM(ITEM2,"0","2","false","0") "," POD_ITEM(ITEM3,"0","0","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(rf_podcast_queue(&db,ITEM3,"enqueue",0,7,NULL));
  assert(ordinal(&db,ITEM3)==3);
  assert(rf_podcast_queue(&db,ITEM3,"move",0,7,ITEM));
  assert(ordinal(&db,ITEM3)==1 && ordinal(&db,ITEM)==2 && ordinal(&db,ITEM2)==3);
  assert(rf_podcast_queue(&db,ITEM,"remove",0,7,NULL));
  assert(ordinal(&db,ITEM3)==1 && ordinal(&db,ITEM2)==2 && ordinal(&db,ITEM)==0);
  posts=lookups=0; post_action="enqueue"; post_fields="\"queueVersion\":7"; post_status=200; ack_version=8;
  assert(rf_noc_dispatch(&n,&db) && posts==1 && !strstr(sent,"beforeId"));
  assert(ordinal(&db,ITEM3)==1 && ordinal(&db,ITEM2)==2 && ordinal(&db,ITEM)==0);
  reply=PAGE("10","false","false",CONFIG("8") "," POD_ITEM(ITEM3,"0","3","false","0"));
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(ordinal(&db,ITEM3)==1 && ordinal(&db,ITEM2)==2 && ordinal(&db,ITEM)==0);
  post_action="move"; post_status=409;
  assert(rf_noc_dispatch(&n,&db) && posts==2);
  assert(strstr(sent,"\"beforeId\":\"" ITEM "\""));
  assert(ordinal(&db,ITEM2)==1 && ordinal(&db,ITEM3)==2 && ordinal(&db,ITEM)==0);
  post_action="remove";
  assert(rf_noc_dispatch(&n,&db) && posts==3 && !strstr(sent,"beforeId"));
  assert(ordinal(&db,ITEM)==1 && ordinal(&db,ITEM2)==2 && ordinal(&db,ITEM3)==3);
  assert(!rf_podcast_queue(&db,ITEM2,"move",0,7,ITEM));

  assert(rf_podcast_queue(&db,ITEM2,"move",0,8,ITEM));
  post_action="move"; post_fields="\"queueVersion\":8"; post_status=0;
  assert(rf_noc_dispatch(&n,&db) && posts==4);
  reply="{\"snapshot\":true,\"reset\":true,\"more\":false,\"cursor\":\"" NEXT_EPOCH "2\",\"rows\":["
    CONFIG("1") "," POD_SOURCE "," POD_ITEM(ITEM,"0","1","false","0") ","
    POD_ITEM(ITEM2,"0","2","false","0") "," POD_ITEM(ITEM3,"0","3","false","0") "]}";
  assert(rf_rec_step(&n,&db,1,"")==1 && ordinal(&db,ITEM2)==1);
  exec(&db,"UPDATE noc_intents SET checked=0");
  podcast_receipt(EPOCH "11","move",9);
  assert(rf_noc_dispatch(&n,&db) && posts==4 && lookups==1);
  assert(ordinal(&db,ITEM)==1 && ordinal(&db,ITEM2)==2 && ordinal(&db,ITEM3)==3);
  assert(scalar(&db,"SELECT version FROM rec_pod_state")==1);
  rf_store_close(&db);
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

int main(void)
{
  news(); podcast_projection(); upgrade_retry_after_full(); replace_keeps_projection_and_buckets_in_sync();
  podcast_outbox(); podcast_queue_and_epoch(); podcast_rejection();
  puts("rec-test ok");
}
