/* Included by noc_assets.c. A source is immutable. Pack aliases share one
 * derivative; the last asset reference owns deletion through noc_bytes.
 * Granted chat photos retain their existing generation-bound tickets. */
#define IMAGE_ROLE "CASE WHEN part=-4 THEN 2 WHEN part>=0 OR event GLOB 'podart:*' THEN 1 " \
  "WHEN event GLOB 'rec:*' THEN 4 WHEN part=-1 AND kind IN (0,2) THEN 3 END"
#define IMAGE_SEED "INSERT OR IGNORE INTO noc_variants(content,role) SELECT content," IMAGE_ROLE \
  " FROM noc_assets WHERE content IS NOT NULL AND (" IMAGE_ROLE ") IS NOT NULL AND "

static int variant_upgrade(RFStore *db)
{
  return sqlite3_exec(db->db,
    "CREATE TABLE IF NOT EXISTS noc_variants(id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "content INTEGER UNIQUE NOT NULL,role INTEGER NOT NULL,version INTEGER NOT NULL DEFAULT 0,"
    "retry INTEGER NOT NULL DEFAULT 0,body BLOB);"
    "CREATE INDEX IF NOT EXISTS variant_work ON noc_variants(retry,id) WHERE version=0;"
    "CREATE TABLE IF NOT EXISTS noc_variant_cursor(slot INTEGER PRIMARY KEY,last INTEGER NOT NULL);"
    "INSERT OR IGNORE INTO noc_variant_cursor VALUES(1,0);"
    "CREATE TRIGGER IF NOT EXISTS variant_drop AFTER DELETE ON noc_bytes BEGIN "
    "DELETE FROM noc_variants WHERE content=old.id; END;"
    "CREATE TRIGGER IF NOT EXISTS variant_queue AFTER UPDATE OF content ON noc_assets "
    "WHEN new.content IS NOT NULL BEGIN " IMAGE_SEED "id=new.id; END;",NULL,NULL,NULL);
}

/* Bounded metadata-only migration. No installation-time payload scan. */
int rf_variant_seed(RFStore *db)
{
  sqlite3_stmt *s=NULL;
  int more=sqlite3_prepare_v2(db->db,"SELECT slot FROM noc_variant_cursor WHERE last>=0 ORDER BY slot LIMIT 1",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  sqlite3_finalize(s);
  if (!more || rf_store_begin(db)!=SQLITE_OK) return 0;
  int ok=sqlite3_exec(db->db,more==2 ?
    "INSERT OR IGNORE INTO noc_assets(room,event,part,kind) SELECT id,'podart:'||artwork,-1,1 FROM "
    "(SELECT id,stage,artwork FROM rec_podcasts WHERE rowid>(SELECT last FROM noc_variant_cursor WHERE slot=2) "
    "ORDER BY rowid LIMIT 128) WHERE stage=0 AND artwork!='';"
    "UPDATE noc_variant_cursor SET last=coalesce((SELECT rowid FROM rec_podcasts WHERE rowid>last ORDER BY rowid LIMIT 1 OFFSET 127),-1) WHERE slot=2" :
    IMAGE_SEED "id IN (SELECT id FROM noc_assets WHERE id>"
    "(SELECT last FROM noc_variant_cursor WHERE slot=1) ORDER BY id LIMIT 128);"
    "UPDATE noc_variant_cursor SET last=coalesce((SELECT id FROM noc_assets WHERE id>last ORDER BY id LIMIT 1 OFFSET 127),-1) WHERE slot=1",
    NULL,NULL,NULL)==SQLITE_OK && rf_store_commit(db)==SQLITE_OK;
  if (!ok) (void)rf_store_rollback(db);
  return ok;
}

int rf_variant_next(RFStore *db,RFAsset *key)
{
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT room,event,part,kind FROM noc_assets WHERE content=(SELECT content FROM noc_variants "
    "WHERE version=0 AND retry<=?1 ORDER BY retry,id LIMIT 1) LIMIT 1",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_int64(s,1,time(NULL))==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW &&
    sqlite3_column_bytes(s,0)<(int)sizeof key->room && sqlite3_column_bytes(s,1)<(int)sizeof key->event;
  if (ok) {
    strcpy(key->room,(const char *)sqlite3_column_text(s,0));
    strcpy(key->event,(const char *)sqlite3_column_text(s,1));
    key->part=sqlite3_column_int(s,2); key->kind=sqlite3_column_int(s,3);
  }
  sqlite3_finalize(s);
  return ok;
}

char *rf_variant_read(RFStore *db,const RFAsset *key,int64_t now,size_t *size,
                      int64_t *ticket,int *role,int *prepared)
{
  *size=0; *ticket=0; *role=0; *prepared=0;
  char *data=NULL;
  for (int pass=0;pass<2;++pass) {
    sqlite3_stmt *s=NULL;
    int found=sqlite3_prepare_v2(db->db,"SELECT v.id,CASE WHEN v.version=1 AND v.body IS NOT NULL THEN v.body "
      "ELSE (SELECT body FROM noc_bytes WHERE id=a.content) END,v.role,v.version FROM noc_assets a "
      "JOIN noc_variants v ON v.content=a.content WHERE a.room=?1 AND a.event=?2 AND a.part=?3 AND v.retry<=?4",
      -1,&s,NULL)==SQLITE_OK && bind(s,key->room,key->event,key->part) && sqlite3_bind_int64(s,4,time(NULL))==SQLITE_OK;
    if (found) data=thumbnail_blob(s,ticket,size,16*1024*1024);
    if (data) { *role=sqlite3_column_int(s,2); *prepared=sqlite3_column_int(s,3)==1; }
    sqlite3_finalize(s);
    if (data || pass || !found) break;
    /* Demand before the migration cursor. Do not write on an ordinary miss. */
    if (sqlite3_prepare_v2(db->db,"SELECT 1 FROM noc_assets WHERE room=?1 AND event=?2 AND part=?3 "
        "AND content IS NOT NULL AND NOT EXISTS(SELECT 1 FROM noc_variants v WHERE v.content=noc_assets.content)",-1,&s,NULL)!=SQLITE_OK) break;
    int legacy=bind(s,key->room,key->event,key->part) && sqlite3_step(s)==SQLITE_ROW;
    sqlite3_finalize(s);
    if (!legacy) break;
    if (sqlite3_prepare_v2(db->db,IMAGE_SEED "room=?1 AND event=?2 AND part=?3",-1,&s,NULL)==SQLITE_OK &&
        bind(s,key->room,key->event,key->part)) (void)sqlite3_step(s);
    sqlite3_finalize(s);
  }
  if (data && now) asset_touch(db,key,now);
  return data;
}

void rf_variant_retry(RFStore *db,int64_t ticket,int broken)
{
  sqlite3_stmt *s=NULL;
  if (sqlite3_prepare_v2(db->db,"UPDATE noc_variants SET version=0,retry=?1 WHERE id=?2",-1,&s,NULL)==SQLITE_OK &&
      sqlite3_bind_int64(s,1,broken ? time(NULL)+300 : 0)==SQLITE_OK && sqlite3_bind_int64(s,2,ticket)==SQLITE_OK)
    (void)sqlite3_step(s);
  sqlite3_finalize(s);
}

int rf_variant_finish(RFStore *db,int64_t ticket,const void *bytes,size_t size)
{
  if (!ticket || size>RF_THUMB_MAX || (size && !bytes) || rf_store_begin(db)!=SQLITE_OK) return 0;
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,"UPDATE noc_variants SET body=?1,version=1,retry=0 WHERE id=?2 AND version=0",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_blob(s,1,size ? bytes : NULL,(int)size,SQLITE_STATIC)==SQLITE_OK && sqlite3_bind_int64(s,2,ticket)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)==1;
  sqlite3_finalize(s); s=NULL;
  ok=ok && sqlite3_prepare_v2(db->db,"UPDATE noc_assets SET size=(SELECT length(body) FROM noc_bytes WHERE id=noc_assets.content)+?2 "
    "WHERE content=(SELECT content FROM noc_variants WHERE id=?1)",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_int64(s,1,ticket)==SQLITE_OK && sqlite3_bind_int64(s,2,(int64_t)size)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)>0;
  sqlite3_finalize(s);
  if (ok && trim(db,RF_VISUAL,RF_VISUAL_BYTES) && trim(db,RF_ORIGINAL,RF_ORIGINAL_BYTES) && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}
#undef IMAGE_SEED
#undef IMAGE_ROLE
