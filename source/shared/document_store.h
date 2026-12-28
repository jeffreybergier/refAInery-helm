/* Included by store.c. SQLite's composite keys encode the owner tuple
 * without reserving any character in a native id. Module 4 is MESS mail.
 * slot -1 is the complete message; nonnegative slots are ordered pieces.
 * No partial transfers ever enter this schema. */
// @relation(RF-SW-DOC-008, scope=line, role=Implementation)
static const char document_schema[] =
  "CREATE TABLE IF NOT EXISTS documents("
  "module INTEGER NOT NULL,owner TEXT NOT NULL,id TEXT NOT NULL,box TEXT NOT NULL,"
  "slot INTEGER NOT NULL,profile TEXT NOT NULL,ref TEXT NOT NULL,state INTEGER NOT NULL,"
  "revision TEXT NOT NULL,bytes INTEGER NOT NULL,markdown TEXT,assets TEXT NOT NULL,"
  "title TEXT NOT NULL,subtitle TEXT NOT NULL,"
  "PRIMARY KEY(module,owner,id,box,slot,profile));"
  "CREATE INDEX IF NOT EXISTS document_ref ON documents(module,ref);"
  "CREATE TRIGGER IF NOT EXISTS document_entry_drop AFTER DELETE ON entries BEGIN "
  "DELETE FROM documents WHERE module=old.module AND owner=old.thread AND id=old.id; END;"
  "CREATE TRIGGER IF NOT EXISTS document_room_drop AFTER DELETE ON threads WHEN old.module=1 BEGIN "
  "DELETE FROM documents WHERE module=old.module AND owner=old.id; END;";

static sqlite3_stmt *doc_lookup(RFStore *db,RFModule module,const char *thread,const char *id,int slot,int compact)
{
  sqlite3_stmt *q=NULL;
  #define DOC_LOOKUP "SELECT state,CASE WHEN ?5 THEN substr(markdown,1,3072) ELSE markdown END " \
    "FROM documents WHERE module=?1 AND owner=?2 AND id=?3 AND box='' AND slot=?4 AND profile='rf-md-1'"
  const char *query=module==RF_FLOOR ?
    DOC_LOOKUP " AND ref=(SELECT 'desc:'||tier FROM noc_transcripts WHERE id=?2)" : DOC_LOOKUP;
  #undef DOC_LOOKUP
  if (sqlite3_prepare_v2(db->db,query,-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_int(q,5,compact)==SQLITE_OK &&
      sqlite3_bind_int(q,1,module)==SQLITE_OK &&
      sqlite3_bind_text(q,2,thread,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,3,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_int(q,4,slot)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW) return q;
  sqlite3_finalize(q);
  return NULL;
}

int rf_doc_piece(RFStore *db,RFModule module,const char *thread,const char *id,int slot,
                 RFDocState *state,char **text)
{
  *text=NULL;
  *state=RF_DOC_STALE;
  if (slot<0 || (module!=RF_MESS && module!=RF_FLOOR)) return 0;
  sqlite3_stmt *q=doc_lookup(db,module,thread,id,slot,0);
  if (!q) return 0;
  *state=(RFDocState)sqlite3_column_int(q,0);
  int art=sqlite3_column_type(q,1)==SQLITE_NULL;
  const unsigned char *value=sqlite3_column_text(q,1);
  if (value) *text=sqlite3_mprintf("%s",value);
  sqlite3_finalize(q);
  return art || *text!=NULL;
}

// @relation(RF-SW-HELM-DOC-011, scope=line, role=Implementation)
static RFDocState rec_document(RFStore *db,const char *id,const char *ref,const char *asset)
{
  sqlite3_stmt *q=NULL;
  RFDocState state=RF_DOC_STALE;
  if (sqlite3_prepare_v2(db->db,"SELECT d.state FROM documents d JOIN rec_visible i ON "
      "i.id=d.owner AND i.ref=d.ref WHERE d.module=3 AND d.owner=?1 AND d.id=?2 AND "
      "d.ref=?2 AND d.profile='rf-md-1' AND (?3 IS NULL OR instr(d.assets, char(34)||?3||char(34))>0)",
      -1,&q,NULL)==SQLITE_OK && sqlite3_bind_text(q,1,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,2,ref,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,3,asset,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW)
    state=(RFDocState)sqlite3_column_int(q,0);
  sqlite3_finalize(q);
  return state;
}

RFDocState rf_rec_doc_state(RFStore *db,const char *id,const char *ref)
{
  RFDocState state=rec_document(db,id,ref,NULL);
  if (state!=RF_DOC_STALE) return state;
  /* A legacy article whose feed can no longer be refreshed is still
   * readable as stale literal text, but never gains resource access. */
  sqlite3_stmt *q=NULL;
  if (sqlite3_prepare_v2(db->db,"SELECT r.state FROM rec_descriptors r JOIN rec_visible i "
      "ON r.id=i.id AND r.ref=i.ref WHERE r.stage=0 AND r.id=?1 AND r.ref=?2 AND r.state>1 "
      "AND NOT EXISTS(SELECT 1 FROM rec_bodies WHERE ref=r.ref)",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,2,ref,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW)
    state=(RFDocState)sqlite3_column_int(q,0);
  sqlite3_finalize(q);
  return state;
}

int rf_rec_asset(RFStore *db,const char *id,const char *ref,const char *asset)
{
  return asset && strlen(asset)==64 && strspn(asset,"0123456789abcdef")==64 &&
    rec_document(db,id,ref,asset)==RF_DOC_READY;
}

// @relation(RF-SW-DOC-009, scope=line, role=Implementation)
static void doc_copy(char *out,size_t cap,const char *src)
{
  size_t n=strlen(src);
  if (n>=cap) {
    n=cap-1;
    while (n && ((unsigned char)src[n]&0xc0)==0x80) --n;
  }
  memcpy(out,src,n);
  out[n]=0;
}

static void doc_preview(RFStore *store,RFModule module,const char *thread,const char *id,RFEntry *row)
{
  sqlite3_stmt *q=doc_lookup(store,module,thread,id,module==RF_FLOOR ? 0 : -1,1);
  if (q) {
    const char *value=(const char *)sqlite3_column_text(q,1);
    row->doc_state=(RFDocState)sqlite3_column_int(q,0);
    doc_copy(row->text,sizeof row->text,value ? value : "[Image]");
    sqlite3_finalize(q);
  }
}
