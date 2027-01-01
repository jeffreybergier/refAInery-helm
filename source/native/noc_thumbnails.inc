/* Included by noc_assets.c. The queue and the derivative are a single row.
 * noc_bytes IDs can be reused after a clear; never reuse a decoder ticket. */
enum { THUMB_VERSION = 1 };
#define THUMB_PHOTO "part=-1 AND kind IN (1,5) AND content IS NOT NULL AND EXISTS(" \
  "SELECT 1 FROM entry_meta m WHERE m.module=1 AND m.thread=room AND m.id=event " \
  "AND m.media_kind='image' AND m.media_available AND NOT m.redacted)"

static int thumbnail_upgrade(RFStore *db)
{
  if (sqlite3_table_column_metadata(db->db,NULL,"noc_thumbnails","version",
      NULL,NULL,NULL,NULL,NULL)==SQLITE_OK) return SQLITE_OK;
  int rc=rf_store_begin(db);
  if (rc!=SQLITE_OK) return rc;
  rc=sqlite3_exec(db->db,
    "CREATE TABLE noc_thumbnails(id INTEGER PRIMARY KEY AUTOINCREMENT,content INTEGER NOT NULL UNIQUE,"
    "version INTEGER NOT NULL DEFAULT 0,body BLOB);"
    "CREATE INDEX thumbnail_work ON noc_thumbnails(version,id);"
    /* asset_replace and asset_drop delete the payload on its last reference.
     * One trigger covers clear, trim, replacement, redaction and room removal. */
    "CREATE TRIGGER thumbnail_drop AFTER DELETE ON noc_bytes BEGIN "
    "DELETE FROM noc_thumbnails WHERE content=old.id; END;"
    "CREATE TRIGGER thumbnail_queue AFTER UPDATE OF content ON noc_assets "
    "WHEN new.content IS NOT NULL AND new.part=-1 AND new.kind IN (1,5) BEGIN "
    "INSERT OR IGNORE INTO noc_thumbnails(content) SELECT content FROM noc_assets "
    "WHERE id=new.id AND " THUMB_PHOTO "; END;"
    "INSERT OR IGNORE INTO noc_thumbnails(content) SELECT content FROM noc_assets WHERE " THUMB_PHOTO,
    NULL,NULL,NULL);
  if (rc==SQLITE_OK) rc=rf_store_commit(db);
  if (rc!=SQLITE_OK && !sqlite3_get_autocommit(db->db)) (void)rf_store_rollback(db);
  return rc;
}
#undef THUMB_PHOTO

static char *thumbnail_blob(sqlite3_stmt *s, int64_t *ticket, size_t *size, int limit)
{
  char *bytes=NULL;
  if (sqlite3_step(s)==SQLITE_ROW) {
    int n=sqlite3_column_bytes(s,1);
    const void *data=n>0 && n<=limit ? sqlite3_column_blob(s,1) : NULL;
    if (data && (bytes=malloc((size_t)n))) {
      memcpy(bytes,data,(size_t)n);
      *ticket=sqlite3_column_int64(s,0);
      *size=(size_t)n;
    }
  }
  return bytes;
}

char *rf_thumbnail_read(RFStore *db, const RFAsset *key, int64_t source, int64_t now,
                        size_t *size, int64_t *ticket)
{
  sqlite3_stmt *s=NULL;
  char *bytes=NULL;
  *size=0;
  *ticket=0;
  if (source && key->part==-1 && sqlite3_prepare_v2(db->db,
      "SELECT t.id,t.body FROM noc_assets a JOIN noc_thumbnails t ON t.content=a.content "
      "JOIN noc_photo_sources p ON p.asset=a.id WHERE a.room=?1 AND a.event=?2 AND a.part=?3 "
      "AND p.generation=?4 AND t.version=?5 AND t.body IS NOT NULL",-1,&s,NULL)==SQLITE_OK &&
      bind(s,key->room,key->event,key->part) && sqlite3_bind_int64(s,4,source)==SQLITE_OK &&
      sqlite3_bind_int(s,5,THUMB_VERSION)==SQLITE_OK)
    bytes=thumbnail_blob(s,ticket,size,RF_THUMB_MAX);
  sqlite3_finalize(s);
  if (bytes && now) asset_touch(db,key,now);
  return bytes;
}

int64_t rf_thumbnail_pending(RFStore *db,int64_t source)
{
  sqlite3_stmt *s=NULL;
  int64_t ticket=0;
  if (source && sqlite3_prepare_v2(db->db,"SELECT t.id FROM noc_photo_sources p JOIN noc_assets a ON a.id=p.asset "
      "JOIN noc_thumbnails t ON t.content=a.content WHERE p.generation=?1 AND t.version<?2",-1,&s,NULL)==SQLITE_OK &&
      sqlite3_bind_int64(s,1,source)==SQLITE_OK && sqlite3_bind_int(s,2,THUMB_VERSION)==SQLITE_OK &&
      sqlite3_step(s)==SQLITE_ROW) ticket=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return ticket;
}

char *rf_thumbnail_next(RFStore *db, int64_t *ticket, size_t *size)
{
  sqlite3_stmt *s=NULL;
  char *bytes=NULL;
  *size=0;
  *ticket=0;
  if (sqlite3_prepare_v2(db->db,
      "SELECT t.id,b.body FROM noc_thumbnails t JOIN noc_bytes b ON b.id=t.content "
      "WHERE t.version<?1 ORDER BY t.version,t.id LIMIT 1",-1,&s,NULL)==SQLITE_OK &&
      sqlite3_bind_int(s,1,THUMB_VERSION)==SQLITE_OK)
    bytes=thumbnail_blob(s,ticket,size,16*1024*1024);
  sqlite3_finalize(s);
  return bytes;
}

void rf_thumbnail_repair(RFStore *db, int64_t ticket)
{
  sqlite3_stmt *s=NULL;
  if (sqlite3_prepare_v2(db->db,"UPDATE noc_thumbnails SET version=0 WHERE id=?1",-1,&s,NULL)==SQLITE_OK &&
      sqlite3_bind_int64(s,1,ticket)==SQLITE_OK) (void)sqlite3_step(s);
  sqlite3_finalize(s);
}

/* A new parent has just inserted noc_bytes on this connection. SQLite
 * restores last_insert_rowid after the queue trigger. Backfill, by contrast,
 * must match the exact ticket it read before dropping the read transaction. */
static int thumbnail_put(RFStore *db, int64_t ticket, const void *bytes, size_t size)
{
  sqlite3_stmt *s=NULL;
  const char *sql=ticket ?
    "UPDATE noc_thumbnails SET body=?1,version=?2 WHERE id=?3 AND version<?2" :
    "UPDATE noc_thumbnails SET body=?1,version=?2 WHERE content=last_insert_rowid()";
  int ok=size<=RF_THUMB_MAX && (!size || bytes) && sqlite3_prepare_v2(db->db,sql,-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_blob(s,1,size ? bytes : NULL,(int)size,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(s,2,THUMB_VERSION)==SQLITE_OK && (!ticket || sqlite3_bind_int64(s,3,ticket)==SQLITE_OK) &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)==1;
  sqlite3_finalize(s);
  return ok;
}

int rf_thumbnail_finish(RFStore *db, int64_t ticket, const void *bytes, size_t size, int64_t limit)
{
  if (ticket<=0 || rf_store_begin(db)!=SQLITE_OK) return 0;
  sqlite3_stmt *s=NULL;
  int ok=thumbnail_put(db,ticket,bytes,size) && sqlite3_prepare_v2(db->db,
    "UPDATE noc_assets SET size=(SELECT length(body) FROM noc_bytes WHERE id=noc_assets.content)+?2 "
    "WHERE content=(SELECT content FROM noc_thumbnails WHERE id=?1)",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_int64(s,1,ticket)==SQLITE_OK && sqlite3_bind_int64(s,2,(int64_t)size)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)>0;
  sqlite3_finalize(s);
  if (ok && trim(db,RF_ORIGINAL,limit) && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}
