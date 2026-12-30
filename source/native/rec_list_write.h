/* Large seen-only changes. Included by rec_sync.h, under the caller's
 * BEGIN IMMEDIATE. The workset is connection-local and the batch flag is
 * cleared before commit; any error must roll back the caller's transaction. */
// @relation(RF-SW-REC-009, scope=range_start, role=Implementation)
static int rec_seen_begin(RFStore *db)
{
  return !sqlite3_get_autocommit(db->db) && sql(db,"INSERT INTO rec_list_batch VALUES('seen');");
}

static int rec_seen_totals(RFStore *db,const char *targets)
{
  /* Each changed ID moves exactly one count, independent of its position in
   * the sorted indexes. Apply net deltas once per affected bucket. */
  return sql(db,"CREATE TEMP TABLE IF NOT EXISTS rec_seen_buckets(source,was,now,progress,listened,n);") &&
    mail_sql(db,"WITH targets(id,seen) AS (%s) "
      "INSERT INTO temp.rec_seen_buckets SELECT k.source,k.seen,d.seen,k.progress,k.history>0,count(*) "
      "FROM targets d CROSS JOIN rec_list_keys k ON k.id=d.id WHERE k.seen IS NOT d.seen GROUP BY 1,2,3,4,5",targets) &&
    sql(db,REC_SEEN_CLOCKS("","SELECT DISTINCT source FROM temp.rec_seen_buckets")
      "WITH moves AS (SELECT source,was AS seen,progress,listened,-n AS n FROM temp.rec_seen_buckets UNION ALL "
      "SELECT source,now,progress,listened,n FROM temp.rec_seen_buckets) "
      "INSERT INTO rec_list_totals SELECT source,seen,progress,listened,sum(n) FROM moves GROUP BY 1,2,3,4 HAVING sum(n)!=0 "
      "ON CONFLICT(source,seen,progress,listened) DO UPDATE SET n=n+excluded.n;"
      "DELETE FROM rec_list_totals WHERE n=0;DELETE FROM temp.rec_seen_buckets;");
}

static int rec_seen_update(RFStore *db,const char *query,int targets)
{
  if (targets<4096) return sql(db,query);

  /* A large ID-ordered update revisits many date-index leaves. Give this
   * statement a bounded pager budget, without changing durability, the busy
   * timeout, or cache policy on any other connection. */
  sqlite3_stmt *s=NULL;
  int rc=sqlite3_prepare_v2(db->db,"SELECT cache_size,page_size FROM pragma_cache_size(),pragma_page_size()",-1,&s,NULL);
  if (rc==SQLITE_OK) rc=sqlite3_step(s);
  int pages=rc==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  int page_size=rc==SQLITE_ROW ? sqlite3_column_int(s,1) : 0;
  int64_t kib=pages<0 ? -(int64_t)pages : pages*(int64_t)page_size/1024;
  sqlite3_finalize(s);
  if (rc!=SQLITE_ROW || kib>=8192) return sql(db,query);

  char restore[64];
  sqlite3_snprintf(sizeof restore,restore,"PRAGMA cache_size=%d",pages);
  int ok=sql(db,"PRAGMA cache_size=-8192;") && sql(db,query);
  return sql(db,restore) && ok;
}

static int rec_seen_finish(RFStore *db)
{
  return sql(db,"UPDATE rec_list_pending_version SET version=version+1 WHERE changes()>0;"
    "DELETE FROM rec_list_batch WHERE kind='seen';");
}

int rf_rec_mark_scope(RFStore *db,const char *scope,const char *op,int seen)
{
  /* A feed has the same items in either collection. Folder IDs are
   * collection-qualified; walk each collection independently. Keep every
   * member's intent, even those currently seen (future deltas can unsee).
   * Automatic rowids append unless SQLite has hit the maximum rowid. */
  char *targets=sqlite3_mprintf("SELECT p.id,p.desired FROM rec_pending p WHERE p.op=%Q AND "
    "((SELECT max(rowid) FROM rec_pending)<9223372036854775807 OR p.rowid="
    "(SELECT rowid FROM rec_pending WHERE id=p.id ORDER BY rowid DESC LIMIT 1))",op);
  char *update=targets ? sqlite3_mprintf(
    "UPDATE rec_list_keys SET seen=%d WHERE seen IS NOT %d AND id IN (SELECT id FROM (%s))",seen,seen,targets) : NULL;
  int news=!strcmp(scope,"news-all"),progress=!strcmp(scope,"podcast-progress");
  int shows=progress || !strcmp(scope,"podcast-all");
  int inserted=update && rec_seen_begin(db) && (news || shows ? mail_sql(db,
    "INSERT INTO rec_pending SELECT id,%Q,%d,NULL FROM rec_list_keys WHERE source IN "
    "(SELECT id FROM %s WHERE stage=0 AND active=1) %s ORDER BY id",op,seen,
    news ? "rec_sources" : "rec_shows",progress ? "AND progress=1" : "") : mail_sql(db,
    "WITH RECURSIVE news(id) AS (SELECT %Q UNION SELECT f.id FROM rec_folders f JOIN news n ON f.parent=n.id WHERE f.stage=0),"
    "pod(id) AS (SELECT %Q UNION SELECT f.id FROM rec_show_folders f JOIN pod p ON f.parent=p.id WHERE f.stage=0),"
    "sources(id) AS (SELECT id FROM rec_sources WHERE stage=0 AND active=1 AND (id=%Q OR id IN "
    "(SELECT source FROM rec_folders WHERE stage=0 AND id IN news)) UNION "
    "SELECT id FROM rec_shows WHERE stage=0 AND active=1 AND (id=%Q OR id IN "
    "(SELECT source FROM rec_show_folders WHERE stage=0 AND id IN pod))) "
    "INSERT INTO rec_pending SELECT id,%Q,%d,NULL FROM rec_items WHERE stage=0 AND source IN sources ORDER BY id",
    scope,scope,scope,scope,op,seen));
  int n=inserted ? sqlite3_changes(db->db) : 0;
  int ok=n>0 && rec_seen_totals(db,targets) && rec_seen_update(db,update,n) && rec_seen_finish(db);
  sqlite3_free(update);
  sqlite3_free(targets);
  return ok;
}

static int rec_drop_pending_bulk(RFStore *db,const char *where)
{
  /* Capture distinct affected IDs, then resolve the remaining overlays (or
   * canonical read) exactly once for each. A vanished item has no key. */
  if (!rec_seen_begin(db) || !sql(db,
      "CREATE TEMP TABLE IF NOT EXISTS rec_seen_delta(id TEXT PRIMARY KEY,seen INTEGER) WITHOUT ROWID;") || !mail_sql(db,
      "INSERT OR IGNORE INTO temp.rec_seen_delta(id) SELECT id FROM rec_pending WHERE %s;"
      "DELETE FROM rec_pending WHERE %s",where,where)) return 0;
  int n=sqlite3_changes(db->db);
  return sql(db,
    "UPDATE temp.rec_seen_delta SET seen=(SELECT " REC_PENDING_SEEN("i.id","i.read")
    " FROM rec_items i WHERE i.stage=0 AND i.id=rec_seen_delta.id);"
    "DELETE FROM temp.rec_seen_delta WHERE seen IS NULL OR seen IS "
    "(SELECT seen FROM rec_list_keys WHERE id=rec_seen_delta.id);") &&
    rec_seen_totals(db,"SELECT id,seen FROM temp.rec_seen_delta") && rec_seen_update(db,
    "UPDATE rec_list_keys SET seen=(SELECT seen FROM temp.rec_seen_delta d WHERE d.id=rec_list_keys.id) "
    "WHERE id IN (SELECT id FROM temp.rec_seen_delta);",n) &&
    rec_seen_finish(db) && sql(db,"DELETE FROM temp.rec_seen_delta;");
}

static int rec_drop_pending(RFStore *db,const char *where,int publishing)
{
  /* A snapshot will reconcile after all covered overlays are removed. */
  if (!publishing) {
    /* Keep the cheap row path for small receipts and single-item rejects.
     * Stop probing as soon as there are enough targets to amortize setup. */
    enum { batch_min=64 };
    char *query=sqlite3_mprintf("SELECT count(*) FROM (SELECT 1 FROM rec_pending WHERE %s LIMIT %d)",where,batch_min);
    sqlite3_stmt *s=NULL;
    int rc=query ? sqlite3_prepare_v2(db->db,query,-1,&s,NULL) : SQLITE_NOMEM;
    sqlite3_free(query);
    if (rc==SQLITE_OK) rc=sqlite3_step(s);
    int count=rc==SQLITE_ROW ? sqlite3_column_int(s,0) : -1;
    sqlite3_finalize(s);
    if (count<=0) return count==0;
    if (count==batch_min) return rec_drop_pending_bulk(db,where);
  }
  return mail_sql(db,"DELETE FROM rec_pending WHERE %s",where);
}

int rf_rec_reject_read(RFStore *db,const char *op)
{
  char *where=sqlite3_mprintf("op=%Q",op);
  int ok=where && rec_drop_pending(db,where,0);
  sqlite3_free(where);
  return ok;
}
// @relation(RF-SW-REC-009, scope=range_end)

// @relation(RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static int rec_retire(RFStore *db,int publishing)
{
  /* Receipt recovery changes overlays, never the canonical rows. */
  const char *covered="until IS NOT NULL AND (substr(until,1,36) IN rec_retired_epochs OR EXISTS("
    "SELECT 1 FROM cursors WHERE module=3 AND substr(cursor,1,36)=substr(until,1,36) "
    "AND CAST(substr(cursor,38) AS INTEGER)>=CAST(substr(until,38) AS INTEGER)))";
  return rec_drop_pending(db,covered,publishing) && mail_sql(db,"DELETE FROM rec_pod_pending WHERE %s",covered);
}

int rf_rec_retire(RFStore *db) { return rec_retire(db,0); }
// @relation(RF-SW-REC-POD-004, scope=range_end)
#undef REC_PENDING_SEEN
#undef REC_SEEN_CLOCKS
