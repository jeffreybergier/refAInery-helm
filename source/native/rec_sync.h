/* Included by noc_sync.c. Stage reset pages alongside the readable generation.
 * The cursor belongs to the readable generation, never to a partial reset. */
#include "rec_podcast_sync.h"
#include "rec_podcast_order.h"
#include "rec_snapshot_schema.h"
#include "rec_list_schema.h"
#include "rec_list_write.h"

static const char *rec_cursor_part(const char *p)
{
  size_t digits=strspn(p,"0123456789");
  if (!digits || digits>19 || (digits==19 && strncmp(p,"9223372036854775807",19)>0)) return NULL;
  return p+digits;
}

int rf_rec_cursor_valid(const char *cursor,int continuation)
{
  if (!cursor || strlen(cursor)<38 || cursor[36]!=':') return 0;
  for (size_t i=0;i<36;++i) {
    if (i==8 || i==13 || i==18 || i==23) {
      if (cursor[i]!='-') return 0;
    } else if (!strchr("0123456789abcdef",cursor[i])) return 0;
  }
  const char *end=rec_cursor_part(cursor+37);
  if (end && continuation && *end==':') end=rec_cursor_part(end+1);
  return end && !*end;
}
// @relation(RF-SW-REC-008, scope=range_start, role=Implementation)
int rf_rec_init(RFStore *db)
{
  if (sqlite3_table_column_metadata(db->db,NULL,"noc_assets","content",NULL,NULL,NULL,NULL,NULL)!=SQLITE_OK) {
    int upgrade=rf_assets_upgrade(db);
    if (upgrade!=SQLITE_OK) return upgrade;
  }
  int rc=rf_store_begin(db);
  if (rc!=SQLITE_OK) return rc;
  int ok=sql(db,
    "CREATE TABLE IF NOT EXISTS rec_state(stage INTEGER PRIMARY KEY,status TEXT,next TEXT);"
    "CREATE TABLE IF NOT EXISTS rec_sources(stage INTEGER,id TEXT,title TEXT,active INTEGER,failed INTEGER,success INTEGER,PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_folders(stage INTEGER,source TEXT,id TEXT,title TEXT,parent TEXT,PRIMARY KEY(stage,source,id));"
    "CREATE INDEX IF NOT EXISTS rec_folder ON rec_folders(stage,id,source);"
    "CREATE TABLE IF NOT EXISTS rec_items(stage INTEGER,id TEXT,source TEXT,stamp INTEGER,title TEXT,author TEXT,"
    "url TEXT,summary TEXT,kind TEXT,ref TEXT,read INTEGER,PRIMARY KEY(stage,id));"
    "CREATE INDEX IF NOT EXISTS rec_ref ON rec_items(stage,ref);"
    "CREATE INDEX IF NOT EXISTS rec_order ON rec_items(stage,stamp DESC,id);"
    "CREATE INDEX IF NOT EXISTS rec_source ON rec_items(stage,source,stamp DESC,id);"
    "CREATE TABLE IF NOT EXISTS rec_descriptors(stage INTEGER,id TEXT,ref TEXT,state INTEGER,revision TEXT,"
    "PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_bodies(ref TEXT PRIMARY KEY,body TEXT,bytes INTEGER);"
    "CREATE TABLE IF NOT EXISTS rec_pending(id TEXT,op TEXT,desired INTEGER,until TEXT,PRIMARY KEY(id,op));"
    "CREATE INDEX IF NOT EXISTS rec_op ON rec_pending(op);"
    "CREATE VIEW IF NOT EXISTS rec_visible AS SELECT i.*,s.title AS publisher,s.active,"
    "coalesce((SELECT desired FROM rec_pending p WHERE p.id=i.id ORDER BY p.rowid DESC LIMIT 1),i.read) AS seen "
    "FROM rec_items i JOIN rec_sources s ON s.stage=0 AND s.id=i.source WHERE i.stage=0;");
  if (ok && podcast_schema(db) && rec_snapshot_schema(db) && rec_list_schema(db))
    rc=rf_store_commit(db);
  else {
    rc=sqlite3_errcode(db->db);
    if (rc==SQLITE_OK) rc=SQLITE_ERROR;
  }
  if (rc!=SQLITE_OK && !sqlite3_get_autocommit(db->db)) (void)rf_store_rollback(db);
  return rc;
}
static int rec_row(RFStore *db,const cJSON *row,int stage)
{
  const char *type=str_or(row,"type"), *id=str(row,"id"), *title=str(row,"title");
  if (!strcmp(type,"config")) return rec_config_row(db,row,stage);
  if (!key_ok(id) || !title) return 0;
  if (!strcmp(type,"source")) return rec_source_row(db,row,stage,id,title);
  if (strcmp(type,"item") || !key_ok(str(row,"source")) || !key_ok(str(row,"ref")) ||
      !cJSON_IsBool(get(row,"read"))) return 0;
  const cJSON *descriptor=get(row,"document");
  RFDocState state=wire_state(descriptor);
  if (!state || state==RF_DOC_ATTACHMENT_ONLY ||
      (state==RF_DOC_READY ? (!key_ok(str(descriptor,"revision")) || !valid_assets(get(descriptor,"assets"),1) ||
       !wire_fields(descriptor,5) || !cJSON_IsNumber(get(descriptor,"bytes")) ||
       cJSON_GetNumberValue(get(descriptor,"bytes"))!=number(descriptor,"bytes") ||
       number(descriptor,"bytes")>DOC_LIMIT) : !wire_fields(descriptor,2))) return 0;
  if (!mail_sql(db,"INSERT OR REPLACE INTO rec_descriptors VALUES(%d,%Q,%Q,%d,%Q)",
      stage,id,str(row,"ref"),state,str_or(descriptor,"revision"))) return 0;
  int64_t stamp=number(row,"published");
  if (!stamp) stamp=number(row,"received");
  if (!podcast_item_row(db,row,stage,id)) return 0;
  if (!stage && !mail_sql(db,"DELETE FROM noc_assets WHERE room=%Q AND part=-1 AND event GLOB 'podart:*' "
      "AND event!='podart:'||%Q;INSERT OR IGNORE INTO noc_assets(room,event,part,kind) "
      "SELECT id,'podart:'||artwork,-1,1 FROM rec_podcasts WHERE stage=0 AND id=%Q AND artwork!=''",
      id,str_or(row,"artwork"),id)) return 0;
  return mail_sql(db,"INSERT OR REPLACE INTO rec_items VALUES(%d,%Q,%Q,%lld,%Q,%Q,%Q,%Q,%Q,%Q,%d)",
    stage,id,str(row,"source"),(long long)stamp,title,str_or(row,"author"),str_or(row,"url"),
    str_or(row,"summary"),str_or(row,"kind"),str(row,"ref"),cJSON_IsTrue(get(row,"read")));
}
static int rec_clear_catalog(RFStore *db,int stage)
{
  return mail_sql(db,"DELETE FROM rec_sources WHERE stage=%d;DELETE FROM rec_folders WHERE stage=%d;"
    "DELETE FROM rec_state WHERE stage=%d;DELETE FROM rec_config WHERE stage=%d;"
    "DELETE FROM rec_news_known WHERE stage=%d;DELETE FROM rec_shows WHERE stage=%d;"
    "DELETE FROM rec_show_folders WHERE stage=%d;DELETE FROM rec_pod_order WHERE stage=%d;"
    "DELETE FROM rec_pod_state WHERE stage=%d",stage,stage,stage,stage,stage,stage,stage,stage,stage);
}

static int rec_clear_staging(RFStore *db)
{
  return rec_clear_catalog(db,1) && sql(db,"DELETE FROM rec_items WHERE stage=1;"
    "DELETE FROM rec_descriptors WHERE stage=1;DELETE FROM rec_podcasts WHERE stage=1;");
}

#define REC_STAGED(table,cols) "(SELECT " cols " FROM " table " s WHERE s.stage=1 AND s.id=" table ".id"
/* Keep old rows whose indexed fields still match, and promote only new
 * ones. Avoid an INSERT ... SELECT of a whole snapshot into its own table
 * (SQLite would spool every selected payload before inserting). */
#define REC_PUBLISH_ROWS(table,payload,matching_indexes) \
  "DELETE FROM " table " WHERE stage=0 AND NOT EXISTS" REC_STAGED(table,"1") matching_indexes ");" \
  "UPDATE " table " SET (" payload ")=" REC_STAGED(table,payload) ") WHERE stage=0 " \
    "AND (" payload ") IS NOT " REC_STAGED(table,payload) ");" \
  "DELETE FROM " table " WHERE stage=1 AND EXISTS(SELECT 1 FROM " table " live WHERE live.stage=0 AND live.id=" table ".id);" \
  "UPDATE " table " SET stage=0 WHERE stage=1;"

static int rec_publish_snapshot(RFStore *db)
{
  return sql(db,"INSERT INTO rec_list_batch VALUES('snapshot');"
    REC_PUBLISH_ROWS("rec_items","title,author,url,summary,kind,read",
      " AND (s.source,s.stamp,s.ref) IS (rec_items.source,rec_items.stamp,rec_items.ref)")
    REC_PUBLISH_ROWS("rec_descriptors","ref,state,revision","")
    REC_PUBLISH_ROWS("rec_podcasts","ref,mime,bytes,duration,artwork,season,episode,read_at,expires,eligible,"
      "position,listened,completed,ordinal", "")) && rec_clear_catalog(db,0) && sql(db,
    "UPDATE rec_sources SET stage=0;UPDATE rec_folders SET stage=0;UPDATE rec_state SET stage=0,next=NULL;"
    "UPDATE rec_config SET stage=0;UPDATE rec_news_known SET stage=0;UPDATE rec_shows SET stage=0;"
    "UPDATE rec_show_folders SET stage=0;UPDATE rec_pod_order SET stage=0;"
    "UPDATE rec_pod_state SET stage=0;UPDATE rec_pod_schema SET ready=1;"
    "DELETE FROM noc_assets WHERE event GLOB 'podart:*' AND NOT EXISTS(SELECT 1 FROM rec_podcasts "
    "WHERE stage=0 AND id=room AND 'podart:'||artwork=event);"
    "INSERT OR IGNORE INTO noc_assets(room,event,part,kind) SELECT id,'podart:'||artwork,-1,1 "
    "FROM rec_podcasts WHERE stage=0 AND artwork!=''");
}
#undef REC_PUBLISH_ROWS
#undef REC_STAGED

static int rec_page(RFStore *db,const cJSON *doc,const char *previous,int continuing)
{
  const cJSON *rows=get(doc,"rows"), *row;
  const char *cursor=str_or(doc,"cursor");
  int stage=cJSON_IsTrue(get(doc,"snapshot")), more=cJSON_IsTrue(get(doc,"more")),reset=cJSON_IsTrue(get(doc,"reset"));
  if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows)>100 || !cJSON_IsBool(get(doc,"snapshot")) ||
      !cJSON_IsBool(get(doc,"more")) || !cJSON_IsBool(get(doc,"reset")) || !rf_rec_cursor_valid(cursor,stage && more) ||
      (more && !rows->child) || (!stage && (!*previous || continuing || reset))) return -1;
  if (!stage && !rows->child && !strcmp(cursor,previous)) return 0;
  if (rf_store_begin(db)!=SQLITE_OK) return -1;
  int ok=!stage || (continuing && !reset) || rec_clear_staging(db);
  cJSON_ArrayForEach(row,rows) if (ok) ok=rec_row(db,row,stage);
  if (ok && stage && more) ok=mail_sql(db,"INSERT INTO rec_state VALUES(1,'setup',%Q) "
    "ON CONFLICT(stage) DO UPDATE SET next=excluded.next",cursor);
  else if (ok) {
    if (stage) ok=rec_publish_snapshot(db) && rec_publish_epoch(db,cursor);
    ok=ok && sql(db,"DELETE FROM rec_bodies WHERE NOT EXISTS "
      "(SELECT 1 FROM rec_items WHERE stage=0 AND ref=rec_bodies.ref);"
      "DELETE FROM documents WHERE module=3 AND NOT EXISTS "
      "(SELECT 1 FROM rec_items i JOIN rec_descriptors r ON r.stage=i.stage AND r.id=i.id "
      "WHERE i.stage=0 AND i.id=owner AND i.ref=documents.ref AND r.revision=documents.revision AND r.state=documents.state)") &&
      rf_store_cursor_set(db,RF_REC,cursor)==SQLITE_OK && rec_retire(db,stage) &&
      (!stage || rec_list_publish(db)) && rf_rec_podcast_order(db);
  }
  return finish(db,ok) ? (more?2:1) : -1;
}
// @relation(RF-SW-REC-008, scope=range_end)

// @relation(RF-SW-REC-012, scope=range_start, role=Implementation)
static int rec_hydrate(const RFNoc *noc,RFStore *db,const char *wanted)
{
  /* Pin selection, then at most 63 other full-size values. Never enter a
   * fetch/evict loop when every article is at the 2 MiB limit. */
  char *query=sqlite3_mprintf("SELECT group_concat(ref) FROM (SELECT DISTINCT i.ref FROM ("
    "SELECT id,ref FROM rec_items WHERE stage=0 AND id=%Q UNION ALL "
    "SELECT id,ref FROM (SELECT id,ref FROM rec_items WHERE stage=0 AND id!=%Q ORDER BY stamp DESC,id LIMIT 63)) i "
    "LEFT JOIN rec_descriptors r ON r.stage=0 AND r.id=i.id AND r.ref=i.ref "
    "WHERE NOT EXISTS(SELECT 1 FROM documents d WHERE d.module=3 AND d.owner=i.id AND d.id=i.ref "
    "AND d.profile='rf-md-1') AND r.state=1 LIMIT 4)",wanted,wanted);
  char *refs=query ? mail_scalar(db,query) : NULL;
  sqlite3_free(query);
  /* A selected pre-upgrade row may already reference a current publication
   * made before this client upgraded. Probe it alone, never in a batch of
   * known-good refs: REC returns 404 for an entire mixed batch. */
  if (!refs && key_ok(wanted)) {
    query=sqlite3_mprintf("SELECT i.ref FROM rec_items i WHERE stage=0 AND id=%Q "
      "AND NOT EXISTS(SELECT 1 FROM rec_descriptors r WHERE r.stage=0 AND r.id=i.id) "
      "AND NOT EXISTS(SELECT 1 FROM documents d WHERE module=3 AND owner=i.id AND d.id=i.ref)",wanted);
    refs=query ? mail_scalar(db,query) : NULL;
    sqlite3_free(query);
  }
  if (!refs) return 0;
  int restart=1;
retry_batch:;
  long status=0;
  char *path=sqlite3_mprintf("/api/rec/bodies?refs=%s&format=doc-v1",refs);
  cJSON *doc=path ? json_status(noc,path,NULL,&status) : NULL;
  sqlite3_free(path);
  const cJSON *rows=get(doc,"bodies"), *row;
  const char *next=refs;
  int ok=cJSON_IsArray(rows) && rows->child;
  cJSON_ArrayForEach(row,rows) {
    const char *ref=str(row,"ref");
    if (!ok || !key_ok(ref) || strncmp(ref,next,64)) { ok=0; break; }
    next+=64;
    if (*next==',') ++next;
    path=sqlite3_mprintf("/api/rec/bodies?refs=%s&format=doc-v1",ref);
    ok=path && wire_fields(row,2) && assemble(noc,cJSON_GetObjectItemCaseSensitive(row,"document"),RF_REC,path,ref,&status);
    sqlite3_free(path);
  }
  if (!ok && status==409 && restart) {
    cJSON_Delete(doc);
    restart=0;
    goto retry_batch;
  }
  ok=ok && !*next && rf_store_begin(db)==SQLITE_OK;
  if (ok) {
    cJSON_ArrayForEach(row,rows) {
      const char *ref=str(row,"ref");
      const cJSON *value=get(row,"document");
      sqlite3_stmt *s=NULL;
      int found=0,rc=sqlite3_prepare_v2(db->db,"SELECT i.id,r.revision,r.state FROM rec_items i "
        "LEFT JOIN rec_descriptors r ON r.stage=0 AND r.id=i.id AND r.ref=i.ref WHERE i.stage=0 AND i.ref=?1",-1,&s,NULL);
      if (rc==SQLITE_OK) rc=sqlite3_bind_text(s,1,ref,-1,SQLITE_STATIC);
      while (ok && rc==SQLITE_OK && (rc=sqlite3_step(s))==SQLITE_ROW) {
        const char *id=(const char *)sqlite3_column_text(s,0);
        const char *revision=(const char *)sqlite3_column_text(s,1);
        int state=sqlite3_column_int(s,2);
        ok=(!state || (state==(int)wire_state(value) && !strcmp(revision,str_or(value,"revision")))) &&
          publish_doc(db,RF_REC,id,ref,"",-1,ref,value,1,"","");
        const cJSON *asset;
        cJSON_ArrayForEach(asset,get(value,"assets")) {
          if (!ok) break;
          char event[140];
          sqlite3_snprintf(sizeof event,event,"rec:%s:%s",ref,cJSON_GetStringValue(asset));
          ok=rf_asset_schedule(db,id,event,-1,RF_ORIGINAL);
        }
        found=1;
        rc=SQLITE_OK;
      }
      sqlite3_finalize(s);
      ok=ok && found && rc==SQLITE_DONE && mail_sql(db,"INSERT OR REPLACE INTO rec_bodies VALUES(%Q,%Q,%d)",
        ref,str_or(value,"markdown"),(int)number(value,"bytes"));
      if (!ok) break;
    }
    ok=finish(db,ok && mail_sql(db,"DELETE FROM rec_bodies WHERE rowid IN (SELECT n FROM (SELECT rowid n,"
      "sum(bytes) OVER(ORDER BY rowid DESC) total FROM rec_bodies) WHERE total>134217728) "
      "AND ref NOT IN (SELECT ref FROM rec_items WHERE stage=0 AND id=%Q);"
      "DELETE FROM documents WHERE module=3 AND ref NOT IN (SELECT ref FROM rec_bodies)",wanted));
  }
  cJSON_Delete(doc); sqlite3_free(refs);
  return ok ? 1 : status==401 ? RF_UNAUTHORIZED : -1;
}
// @relation(RF-SW-REC-012, scope=range_end)
int rf_rec_step(const RFNoc *noc,RFStore *db,int catalog,const char *selected)
{
  if (!catalog) return rec_hydrate(noc,db,selected);
  char cursor[RF_CURSOR_SIZE];
  if (rf_store_cursor_get(db,RF_REC,cursor)!=SQLITE_OK) return -1;
  /* An empty next value explicitly requests the first upgraded snapshot.
   * NULL means the schema is current and there is no staging continuation. */
  char *next=mail_scalar(db,"SELECT coalesce((SELECT next FROM rec_state WHERE stage=1),"
    "(SELECT '' FROM rec_pod_schema WHERE ready=0))");
  const char *saved=next ? next : cursor;
  char *path=sqlite3_mprintf("/api/rec/sync?format=doc-v1%s%s",*saved?"&cursor=":"",saved);
  RFResponse r={0};
  cJSON *doc=NULL;
  int delivered=path && rf_noc_request(noc,path,NULL,&r);
  if (delivered && r.status==200 && r.data && !memchr(r.data,0,r.length) && document_json(r.data,r.length))
    doc=cJSON_ParseWithOpts(r.data,NULL,1);
  int result=doc ? rec_page(db,doc,saved,next && *next) :
    delivered && r.status==401 ? RF_UNAUTHORIZED : delivered && r.status==404 ? -2 : -1;
  sqlite3_free(next); sqlite3_free(path); cJSON_Delete(doc); rf_noc_response_free(&r);
  return result;
}
