// @relation(RF-SW-HELM-033, scope=line, role=Implementation)
/* Metadata changes ownership without rewriting either blob. Never put a
 * path, display name, native handle or inline payload into an outbox row. */
static const char photo_schema[]=
  "CREATE TABLE IF NOT EXISTS photo_grants(room TEXT PRIMARY KEY,provider TEXT,account TEXT);"
  "CREATE TABLE IF NOT EXISTS photo_items(key INTEGER PRIMARY KEY AUTOINCREMENT,room TEXT NOT NULL,"
  "provider TEXT NOT NULL,account TEXT NOT NULL,format INTEGER,size INTEGER,w INTEGER,h INTEGER,"
  "operation TEXT UNIQUE);"
  "CREATE UNIQUE INDEX IF NOT EXISTS photo_drafts ON photo_items(room,provider,account) WHERE operation IS NULL;"
  "CREATE TABLE IF NOT EXISTS photo_bytes(key INTEGER PRIMARY KEY,original BLOB NOT NULL);"
  "CREATE TABLE IF NOT EXISTS photo_previews(key INTEGER PRIMARY KEY,preview BLOB NOT NULL);"
  "CREATE TRIGGER IF NOT EXISTS photo_immutable BEFORE UPDATE ON photo_bytes BEGIN "
  "SELECT RAISE(ABORT,'Immutable photo'); END;"
  "CREATE TRIGGER IF NOT EXISTS photo_cleanup AFTER DELETE ON photo_items BEGIN "
  "DELETE FROM photo_bytes WHERE key=old.key; DELETE FROM photo_previews WHERE key=old.key; END;"
  "CREATE TRIGGER IF NOT EXISTS photo_discard AFTER DELETE ON outbox BEGIN "
  "DELETE FROM photo_items WHERE operation=old.operation; END;"
  "CREATE TRIGGER IF NOT EXISTS photo_accepted AFTER UPDATE OF state ON outbox WHEN new.state=3 BEGIN "
  "DELETE FROM photo_bytes WHERE key=(SELECT key FROM photo_items WHERE operation=new.operation); END;";

int rf_photo_lookup(RFStore *db,const char *room,RFPhoto *d)
{
  *d=(RFPhoto){0};
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,
    "SELECT t.provider,t.account,g.room IS NOT NULL,p.key,p.format,p.size,p.w,p.h FROM noc_targets t "
    "LEFT JOIN photo_grants g ON g.room=t.id AND g.provider=t.provider AND g.account=t.account "
    "LEFT JOIN photo_items p ON p.room=t.id AND p.provider=t.provider AND p.account=t.account AND p.operation IS NULL "
    "WHERE t.module=1 AND t.id=?1 AND t.provider<>'' AND t.account<>''",-1,&q,NULL)==SQLITE_OK &&
    BIND_TEXT(q,1,room)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW &&
    sqlite3_column_bytes(q,0)<RF_ID_SIZE && sqlite3_column_bytes(q,1)<RF_ID_SIZE;
  if (ok) {
    strcpy(d->provider,(const char *)sqlite3_column_text(q,0));
    strcpy(d->account,(const char *)sqlite3_column_text(q,1));
    d->allowed=sqlite3_column_int(q,2); d->key=sqlite3_column_int64(q,3);
    d->format=sqlite3_column_int(q,4); d->size=sqlite3_column_int(q,5);
    d->w=sqlite3_column_int(q,6); d->h=sqlite3_column_int(q,7);
  }
  sqlite3_finalize(q);
  return ok;
}

static int photo_matches(RFStore *db,const char *room,const RFPhoto *d)
{
  RFPhoto now;
  return rf_photo_lookup(db,room,&now) && now.allowed && d->key==now.key &&
    !strcmp(d->provider,now.provider) && !strcmp(d->account,now.account);
}

int rf_photo_save(RFStore *db,const char *room,const RFPhoto *d,const void *data,int n,int format,
                  const void *pixels,int w,int h)
{
  if (!data || n<=0 || n>RF_PHOTO_LIMIT || !format || d->key || !d->allowed ||
      (pixels ? w<1 || h<1 || w>RF_PREVIEW_EDGE || h>RF_PREVIEW_EDGE : w || h)) return SQLITE_RANGE;
  int rc=rf_store_begin(db);
  if (rc!=SQLITE_OK) return rc;
  sqlite3_stmt *q=NULL;
  if (!photo_matches(db,room,d)) rc=SQLITE_AUTH;
  if (!rc) rc=sqlite3_prepare_v2(db->db,
    "INSERT INTO photo_items(room,provider,account,format,size,w,h) SELECT ?1,?2,?3,?4,?5,?6,?7 "
    "WHERE ?5+(SELECT coalesce(sum(length(original)),0) FROM photo_bytes)<=33554432",-1,&q,NULL);
  if (!rc) rc=BIND_TEXT(q,1,room);
  if (!rc) rc=BIND_TEXT(q,2,d->provider);
  if (!rc) rc=BIND_TEXT(q,3,d->account);
  if (!rc) rc=sqlite3_bind_int(q,4,format);
  if (!rc) rc=sqlite3_bind_int(q,5,n);
  if (!rc) rc=sqlite3_bind_int(q,6,w);
  if (!rc) rc=sqlite3_bind_int(q,7,h);
  if (!rc && sqlite3_step(q)!=SQLITE_DONE) rc=sqlite3_errcode(db->db);
  sqlite3_finalize(q); q=NULL;
  if (!rc && !sqlite3_changes(db->db)) rc=SQLITE_FULL;
  sqlite3_int64 key=sqlite3_last_insert_rowid(db->db);
  for (int i=0;!rc && i<(pixels ? 2 : 1);i++) {
    rc=sqlite3_prepare_v2(db->db,i ? "INSERT INTO photo_previews VALUES(?1,?2)" :
      "INSERT INTO photo_bytes VALUES(?1,?2)",-1,&q,NULL);
    if (!rc) rc=sqlite3_bind_int64(q,1,key);
    if (!rc) rc=sqlite3_bind_blob(q,2,i ? pixels : data,i ? w*h*4 : n,SQLITE_STATIC);
    if (!rc && sqlite3_step(q)!=SQLITE_DONE) rc=sqlite3_errcode(db->db);
    sqlite3_finalize(q);
  }
  if (!rc) rc=rf_store_commit(db);
  if (rc) (void)rf_store_rollback(db);
  return rc;
}

int rf_photo_remove(RFStore *db,const char *room,const RFPhoto *d)
{
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,"DELETE FROM photo_items WHERE operation IS NULL AND key=?1 "
    "AND room=?2 AND provider=?3 AND account=?4",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_bind_int64(q,1,d->key)==SQLITE_OK && BIND_TEXT(q,2,room)==SQLITE_OK &&
    BIND_TEXT(q,3,d->provider)==SQLITE_OK && BIND_TEXT(q,4,d->account)==SQLITE_OK &&
    sqlite3_step(q)==SQLITE_DONE && sqlite3_changes(db->db)==1;
  sqlite3_finalize(q);
  return ok;
}

int rf_photo_queue(RFStore *db,const char *room,const RFPhoto *d)
{
  if (!d->key || !d->allowed || rf_store_begin(db)!=SQLITE_OK) return 0;
  char operation[RF_OPERATION_SIZE];
  sqlite3_int64 created=(sqlite3_int64)time(NULL);
  rf_operation_id(operation,created);
  char *sql=sqlite3_mprintf(
    "UPDATE photo_items SET operation=%Q WHERE key=%lld AND operation IS NULL;"
    "DELETE FROM photo_previews WHERE key=%lld;"
    "INSERT INTO outbox(operation,module,thread,body,created,state,artwork) "
    "SELECT operation,1,room,'',%lld,0,'' FROM photo_items WHERE key=%lld;"
    "INSERT INTO noc_intents(operation,provider,account) SELECT operation,provider,account "
    "FROM photo_items JOIN photo_bytes USING(key) WHERE key=%lld AND size=length(original);",
    operation,d->key,d->key,created,d->key,d->key);
  int ok=sql && photo_matches(db,room,d) && sqlite3_exec(db->db,sql,NULL,NULL,NULL)==SQLITE_OK && sqlite3_changes(db->db)==1;
  sqlite3_free(sql);
  if (ok && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}
