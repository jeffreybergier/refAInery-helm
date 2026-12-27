/* Included by noc_sync.c. Stage reset pages alongside the readable generation.
 * The cursor belongs to the readable generation, never to a partial reset. */
// @relation(RF-SW-REC-008, scope=range_start, role=Implementation)
int rf_rec_init(RFStore *db)
{
  return sql(db,
    "CREATE TABLE IF NOT EXISTS rec_state(stage INTEGER PRIMARY KEY,status TEXT,next TEXT);"
    "CREATE TABLE IF NOT EXISTS rec_sources(stage INTEGER,id TEXT,title TEXT,active INTEGER,failed INTEGER,success INTEGER,PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_folders(stage INTEGER,source TEXT,id TEXT,title TEXT,parent TEXT,PRIMARY KEY(stage,source,id));"
    "CREATE INDEX IF NOT EXISTS rec_folder ON rec_folders(stage,id,source);"
    "CREATE TABLE IF NOT EXISTS rec_items(stage INTEGER,id TEXT,source TEXT,stamp INTEGER,title TEXT,author TEXT,"
    "url TEXT,summary TEXT,kind TEXT,ref TEXT,read INTEGER,PRIMARY KEY(stage,id));"
    "CREATE INDEX IF NOT EXISTS rec_order ON rec_items(stage,stamp DESC,id);"
    "CREATE INDEX IF NOT EXISTS rec_source ON rec_items(stage,source,stamp DESC,id);"
    "CREATE TABLE IF NOT EXISTS rec_bodies(ref TEXT PRIMARY KEY,body TEXT,bytes INTEGER);"
    "CREATE TABLE IF NOT EXISTS rec_pending(id TEXT,op TEXT,desired INTEGER,until TEXT,PRIMARY KEY(id,op));"
    "CREATE INDEX IF NOT EXISTS rec_op ON rec_pending(op);"
    "CREATE VIEW IF NOT EXISTS rec_visible AS SELECT i.*,s.title AS publisher,s.active,"
    "coalesce((SELECT desired FROM rec_pending p WHERE p.id=i.id ORDER BY p.rowid DESC LIMIT 1),i.read) AS seen "
    "FROM rec_items i JOIN rec_sources s ON s.stage=0 AND s.id=i.source WHERE i.stage=0;");
}
static int rec_row(RFStore *db,const cJSON *row,int stage)
{
  const char *type=str_or(row,"type"), *id=str(row,"id"), *title=str(row,"title");
  if (!strcmp(type,"config")) return str(row,"status") && mail_sql(db,
    "INSERT OR REPLACE INTO rec_state VALUES(%d,%Q,NULL)",stage,str(row,"status"));
  if (!key_ok(id) || !title) return 0;
  if (!strcmp(type,"source")) {
    const cJSON *folders=get(row,"folders"), *f;
    if (!cJSON_IsArray(folders) || !cJSON_IsBool(get(row,"active")) || !mail_sql(db,
      "INSERT OR REPLACE INTO rec_sources VALUES(%d,%Q,%Q,%d,%d,%lld);"
      "DELETE FROM rec_folders WHERE stage=%d AND source=%Q",stage,id,title,
      cJSON_IsTrue(get(row,"active")),cJSON_IsTrue(get(row,"failed")),
      (long long)number(row,"success"),stage,id)) return 0;
    cJSON_ArrayForEach(f,folders) {
      const char *parent=str_or(f,"parent");
      if (!key_ok(str(f,"id")) || !str(f,"title") || (*parent && !key_ok(parent)) || !mail_sql(db,
        "INSERT INTO rec_folders VALUES(%d,%Q,%Q,%Q,%Q)",stage,id,str(f,"id"),str(f,"title"),parent)) return 0;
    }
    return 1;
  }
  if (strcmp(type,"item") || !key_ok(str(row,"source")) || !key_ok(str(row,"ref")) ||
      !cJSON_IsBool(get(row,"read"))) return 0;
  int64_t stamp=number(row,"published");
  if (!stamp) stamp=number(row,"received");
  return mail_sql(db,"INSERT OR REPLACE INTO rec_items VALUES(%d,%Q,%Q,%lld,%Q,%Q,%Q,%Q,%Q,%Q,%d)",
    stage,id,str(row,"source"),(long long)stamp,title,str_or(row,"author"),str_or(row,"url"),
    str_or(row,"summary"),str_or(row,"kind"),str(row,"ref"),cJSON_IsTrue(get(row,"read")));
}
static int rec_clear(RFStore *db,int stage)
{
  return mail_sql(db,"DELETE FROM rec_items WHERE stage=%d;DELETE FROM rec_sources WHERE stage=%d;"
    "DELETE FROM rec_folders WHERE stage=%d;DELETE FROM rec_state WHERE stage=%d",stage,stage,stage,stage);
}
static int rec_page(RFStore *db,const cJSON *doc,const char *previous,int continuing)
{
  const cJSON *rows=get(doc,"rows"), *row;
  const char *cursor=str_or(doc,"cursor");
  int stage=cJSON_IsTrue(get(doc,"snapshot")), more=cJSON_IsTrue(get(doc,"more")),reset=cJSON_IsTrue(get(doc,"reset"));
  if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows)>100 || !cJSON_IsBool(get(doc,"snapshot")) ||
      !cJSON_IsBool(get(doc,"more")) || !cJSON_IsBool(get(doc,"reset")) || strlen(cursor)<38 || strlen(cursor)>128 ||
      cursor[36]!=':' || strspn(cursor,"0123456789abcdef-:")!=strlen(cursor) ||
      (more && !rows->child) || (!stage && (!*previous || continuing || reset))) return -1;
  if (!stage && !rows->child && !strcmp(cursor,previous)) return 0;
  if (rf_store_begin(db)!=SQLITE_OK) return -1;
  int ok=!stage || (continuing && !reset) || rec_clear(db,1);
  cJSON_ArrayForEach(row,rows) if (ok) ok=rec_row(db,row,stage);
  if (ok && stage && more) ok=mail_sql(db,"INSERT INTO rec_state VALUES(1,'setup',%Q) "
    "ON CONFLICT(stage) DO UPDATE SET next=excluded.next",cursor);
  else if (ok) {
    if (stage) ok=rec_clear(db,0) && sql(db,"UPDATE rec_sources SET stage=0;UPDATE rec_items SET stage=0;"
      "UPDATE rec_folders SET stage=0;UPDATE rec_state SET stage=0,next=NULL");
    ok=ok && rf_store_cursor_set(db,RF_REC,cursor)==SQLITE_OK && mail_sql(db,
      "DELETE FROM rec_pending WHERE until IS NOT NULL AND (substr(until,1,36)!=substr(%Q,1,36) "
      "OR CAST(substr(until,38) AS INTEGER)<=CAST(substr(%Q,38) AS INTEGER))",cursor,cursor);
  }
  return finish(db,ok) ? (more?2:1) : -1;
}
// @relation(RF-SW-REC-008, scope=range_end)

// @relation(RF-SW-REC-012, scope=range_start, role=Implementation)
static int rec_hydrate(const RFNoc *noc,RFStore *db,const char *wanted)
{
  /* Prefetch the most recent 256 (<=64 MiB); retain older reads to 128 MiB.
   * Prioritize the selected article, including outside that rolling window. */
  char *query=sqlite3_mprintf("SELECT group_concat(ref) FROM (SELECT ref FROM ("
    "SELECT ref,1 AS priority FROM rec_items WHERE stage=0 AND id=%Q UNION ALL "
    "SELECT ref,0 FROM (SELECT ref FROM rec_items WHERE stage=0 AND id!=%Q ORDER BY stamp DESC,id LIMIT 256)) AS refset "
    "WHERE NOT EXISTS(SELECT 1 FROM rec_bodies b WHERE b.ref=refset.ref) ORDER BY priority DESC LIMIT 8)",wanted,wanted);
  char *refs=query ? mail_scalar(db,query) : NULL;
  sqlite3_free(query);
  if (!refs) return 0;
  char *path=sqlite3_mprintf("/api/rec/bodies?refs=%s",refs);
  cJSON *doc=path ? json_get(noc,path) : NULL;
  sqlite3_free(path);
  const cJSON *rows=get(doc,"bodies"), *row;
  int ok=cJSON_IsArray(rows) && rows->child && rf_store_begin(db)==SQLITE_OK;
  if (ok) {
    const char *next=refs;
    cJSON_ArrayForEach(row,rows) {
      const char *ref=str(row,"ref"),*body=str(row,"body");
      if (!key_ok(ref) || strncmp(ref,next,64) || !body || strlen(body)>262144 || !mail_sql(db,
        "INSERT OR REPLACE INTO rec_bodies VALUES(%Q,%Q,%d)",ref,body,(int)strlen(body))) { ok=0; break; }
      next+=64;
      if (*next==',') ++next;
    }
    ok=finish(db,ok && mail_sql(db,"DELETE FROM rec_bodies WHERE rowid IN (SELECT n FROM (SELECT rowid n,"
      "sum(bytes) OVER(ORDER BY rowid DESC) total FROM rec_bodies) WHERE total>134217728) "
      "AND ref NOT IN (SELECT ref FROM rec_items WHERE stage=0 AND id=%Q)",wanted));
  }
  cJSON_Delete(doc); sqlite3_free(refs);
  return ok ? 1 : -1;
}
// @relation(RF-SW-REC-012, scope=range_end)
int rf_rec_step(const RFNoc *noc,RFStore *db,int catalog,const char *selected)
{
  if (!catalog) return rec_hydrate(noc,db,selected);
  char cursor[RF_CURSOR_SIZE];
  if (rf_store_cursor_get(db,RF_REC,cursor)!=SQLITE_OK) return -1;
  char *next=mail_scalar(db,"SELECT next FROM rec_state WHERE stage=1");
  const char *saved=next ? next : cursor;
  char *path=sqlite3_mprintf("/api/rec/sync%s%s",*saved?"?cursor=":"",saved);
  RFResponse r={0};
  cJSON *doc=NULL;
  if (path && rf_noc_request(noc,path,NULL,&r) && r.status==200 && r.data && !memchr(r.data,0,r.length))
    doc=cJSON_ParseWithOpts(r.data,NULL,1);
  int result=doc ? rec_page(db,doc,saved,next!=NULL) : r.status==404 ? -2 : -1;
  sqlite3_free(next); sqlite3_free(path); cJSON_Delete(doc); rf_noc_response_free(&r);
  return result;
}
