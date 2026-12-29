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

#define DOC_OWNER " FROM documents WHERE module=?1 AND owner=?2 AND id=?3 AND box='' AND profile='rf-md-1'"
#define DOC_FLOOR_TIER " AND ref=(SELECT 'desc:'||tier FROM noc_transcripts WHERE id=?2)"

static sqlite3_stmt *doc_lookup(RFStore *db,RFModule module,const char *thread,const char *id,int slot,int compact)
{
  sqlite3_stmt *q=NULL;
  #define DOC_LOOKUP "SELECT state,CASE WHEN ?5 THEN substr(markdown,1,3072) ELSE markdown END" DOC_OWNER " AND slot=?4"
  const char *query=module==RF_FLOOR ? DOC_LOOKUP DOC_FLOOR_TIER : DOC_LOOKUP;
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

static int doc_pieces(RFStore *store,RFModule module,const char *thread,const char *id,
                      RFDocPiece piece,void *context,int *count)
{
  *count=0;
  sqlite3_stmt *q=NULL;
  #define PIECES " AND slot BETWEEN 0 AND 1023 ORDER BY slot"
  const char *query=module==RF_FLOOR ? "SELECT slot,state,markdown" DOC_OWNER DOC_FLOOR_TIER PIECES :
    "SELECT slot,state,markdown" DOC_OWNER PIECES;
  #undef PIECES
  int rc=sqlite3_prepare_v2(store->db,query,-1,&q,NULL);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(q,1,module);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,2,thread);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,3,id);
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    if (sqlite3_column_int(q,0)!=*count) { rc=SQLITE_OK; break; }
    int is_null=sqlite3_column_type(q,2)==SQLITE_NULL;
    const char *text=(const char *)sqlite3_column_text(q,2);
    if ((!text && !is_null) || !piece(context,(RFDocState)sqlite3_column_int(q,1),text)) break;
    ++*count;
    rc=SQLITE_OK;
  }
  sqlite3_finalize(q);
  /* Match the original slot loop: a gap ends the sequence, an exhausted
   * bound or rejected piece uses the reader/preview fallback. */
  return (rc==SQLITE_OK || rc==SQLITE_DONE) && *count<1024;
}

int rf_doc_floor_pieces(RFStore *store,const char *thread,const char *id,
                        RFDocPiece piece,void *context,int *count)
{
  return doc_pieces(store,RF_FLOOR,thread,id,piece,context,count);
}

int rf_doc_mess_pieces(RFStore *store,const char *thread,const char *id,
                       RFDocPiece piece,void *context,int *count)
{
  return doc_pieces(store,RF_MESS,thread,id,piece,context,count);
}
#undef DOC_OWNER
#undef DOC_FLOOR_TIER

// @relation(RF-SW-HELM-DOC-011, scope=line, role=Implementation)
static RFDocState rec_document(RFStore *db,const char *id,const char *ref,const char *asset,
                               char *revision)
{
  sqlite3_stmt *q=NULL;
  RFDocState state=RF_DOC_STALE;
  if (revision) revision[0]=0;
  if (sqlite3_prepare_v2(db->db,"SELECT d.state,d.revision FROM documents d JOIN rec_visible i ON "
      "i.id=d.owner AND i.ref=d.ref WHERE d.module=3 AND d.owner=?1 AND d.id=?2 AND "
      "d.ref=?2 AND d.profile='rf-md-1' AND (?3 IS NULL OR instr(d.assets, char(34)||?3||char(34))>0)",
      -1,&q,NULL)==SQLITE_OK && sqlite3_bind_text(q,1,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,2,ref,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,3,asset,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW) {
    state=(RFDocState)sqlite3_column_int(q,0);
    if (revision) {
      const unsigned char *text=sqlite3_column_text(q,1);
      int n=sqlite3_column_bytes(q,1);
      if (!text || n>=RF_DOC_REV_SIZE || memchr(text,0,(size_t)n)) state=RF_DOC_UNAVAILABLE;
      else memcpy(revision,text,(size_t)n+1);
    }
  }
  sqlite3_finalize(q);
  return state;
}

RFDocState rf_rec_doc_version(RFStore *db,const char *id,const char *ref,char *revision)
{
  RFDocState state=rec_document(db,id,ref,NULL,revision);
  if (state!=RF_DOC_STALE) return state;
  /* A legacy article whose feed can no longer be refreshed is still
   * readable as stale literal text, but never gains resource access. */
  sqlite3_stmt *q=NULL;
  if (sqlite3_prepare_v2(db->db,"SELECT r.state FROM rec_descriptors r JOIN rec_visible i "
      "ON r.id=i.id AND r.ref=i.ref WHERE r.stage=0 AND r.id=?1 AND r.ref=?2 AND r.state>1",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(q,2,ref,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW)
    state=(RFDocState)sqlite3_column_int(q,0);
  sqlite3_finalize(q);
  return state;
}

RFDocState rf_rec_doc_state(RFStore *db,const char *id,const char *ref)
{
  return rf_rec_doc_version(db,id,ref,NULL);
}

int rf_rec_asset(RFStore *db,const char *id,const char *ref,const char *asset)
{
  return asset && strlen(asset)==64 && strspn(asset,"0123456789abcdef")==64 &&
    rec_document(db,id,ref,asset,NULL)==RF_DOC_READY;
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

static void doc_preview_columns(sqlite3_stmt *q,int state,RFEntry *row)
{
  if (sqlite3_column_type(q,state)==SQLITE_NULL) return;
  const char *value=(const char *)sqlite3_column_text(q,state+1);
  row->doc_state=(RFDocState)sqlite3_column_int(q,state);
  doc_copy(row->text,sizeof row->text,value ? value : "[Image]");
}

/* With no mask, project just slot 0 for the entry page. With a mask, fetch
 * compact pieces only for cards whose layouts are not already retained.
 * Resolve every scope by the actual owner, never the group root's tier. */
static int floor_window_docs(RFStore *store,const char *thread,const RFEntry *rows,size_t n,
                             const unsigned char *wanted,sqlite3_stmt **q)
{
  if (n>RF_PAGE_MAX) return SQLITE_RANGE;
  sqlite3_str *sql=sqlite3_str_new(store->db);
  sqlite3_str_appendall(sql,"WITH page(i,owner,id) AS (VALUES ");
  int keys=0;
  for (size_t i=0;i<n;i++) if (!rows[i].redacted && (!wanted || wanted[i])) {
    sqlite3_str_appendf(sql,"%s(%d,?%d,?%d)",keys ? "," : "",(int)i,2+2*keys,3+2*keys);
    ++keys;
  }
  sqlite3_str_appendall(sql,
    ") SELECT p.i,d.slot,d.state,substr(CAST(d.markdown AS BLOB),1,?1) "
    "FROM page p CROSS JOIN noc_transcripts t ON t.id=p.owner "
    "CROSS JOIN documents d ON d.module=2 AND d.owner=p.owner AND d.id=p.id "
    "AND d.box='' AND d.profile='rf-md-1' AND d.ref='desc:'||t.tier "
    "LEFT JOIN entry_meta m ON m.module=2 AND m.thread=p.owner AND m.id=p.id "
    "WHERE NOT coalesce(m.redacted,0) AND ");
  sqlite3_str_appendall(sql,wanted ? "d.slot BETWEEN 0 AND 1023 ORDER BY p.i,d.slot" : "d.slot=0");
  char *query=sqlite3_str_finish(sql);
  if (!keys) { sqlite3_free(query); return SQLITE_DONE; }
  if (!query) return SQLITE_NOMEM;
  int rc=sqlite3_prepare_v2(store->db,query,-1,q,NULL);
  sqlite3_free(query);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(*q,1,wanted ? RF_FLOOR_PREVIEW_BYTES+1 : RF_TEXT_SIZE);
  int bind=2;
  for (size_t i=0;rc==SQLITE_OK && i<n;i++) if (!rows[i].redacted && (!wanted || wanted[i])) {
    const char *child=*rows[i].origin ? strchr(rows[i].id,'/') : NULL;
    rc=BIND_TEXT(*q,bind++,child ? rows[i].origin : thread);
    if (rc==SQLITE_OK) rc=BIND_TEXT(*q,bind++,child ? child+1 : rows[i].id);
  }
  return rc;
}

static int floor_preview_page(RFStore *store,const char *thread,RFEntry *rows,size_t n)
{
  sqlite3_stmt *q=NULL;
  int rc=floor_window_docs(store,thread,rows,n,NULL,&q);
  /* Standalone stores have no NOC transcript authority. Keep literal rows. */
  if (rc==SQLITE_ERROR && !q) return SQLITE_OK;
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    doc_preview_columns(q,2,rows+sqlite3_column_int(q,0));
    rc=SQLITE_OK;
  }
  sqlite3_finalize(q);
  return rc==SQLITE_DONE ? SQLITE_OK : rc;
}

int rf_doc_floor_window(RFStore *store,const char *thread,const RFEntry *rows,size_t n,
                        const unsigned char *wanted,RFFloorPreviewPiece piece,void *context)
{
  if (!wanted) return 0;
  sqlite3_stmt *q=NULL;
  int rc=floor_window_docs(store,thread,rows,n,wanted,&q),previous=-1,next=0;
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    int row=sqlite3_column_int(q,0);
    if (row!=previous) { previous=row; next=0; }
    if (sqlite3_column_int(q,1)==next) {
      int image=sqlite3_column_type(q,3)==SQLITE_NULL;
      const char *text=(const char *)sqlite3_column_text(q,3);
      if (!text && !image) { rc=SQLITE_NOMEM; break; }
      if (piece(context,(size_t)row,(RFDocState)sqlite3_column_int(q,2),text)) ++next;
      else next=-1;
    }
    rc=SQLITE_OK;
  }
  sqlite3_finalize(q);
  return rc==SQLITE_DONE;
}

static void doc_preview(RFStore *store,RFModule module,const char *thread,const char *id,RFEntry *row)
{
  sqlite3_stmt *q=doc_lookup(store,module,thread,id,module==RF_FLOOR ? 0 : -1,1);
  if (q) {
    doc_preview_columns(q,0,row);
    sqlite3_finalize(q);
  }
}
