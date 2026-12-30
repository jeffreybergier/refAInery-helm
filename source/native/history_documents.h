/* Projection and continuation use the very same scope: HELM requests
 * descending cards at one tier with the selected branch and filters. */
// @relation(RF-SW-FLOOR-DOC-003, scope=line, role=Implementation)
static int history_documents(const RFNoc *noc,RFModule module,const char *thread,
                             const cJSON *item,int tier,unsigned ordinal,size_t *left,long *status,const char *filters)
{
  char room[3*RF_ID_SIZE],event[3*RF_ID_SIZE];
  const int floor=module==RF_FLOOR;
  const cJSON *parts=get(item,floor ? "body" : "parts"), *part;
  if (!encode(room,sizeof room,thread) || ((floor || parts) && !cJSON_IsArray(parts))) return 0;
  if (!floor) {
    const char *id=str_or(item,"id");
    if (!*id || strlen(id)>=RF_ID_SIZE || !encode(event,sizeof event,id)) return 0;
    if (cJSON_IsTrue(get(item,"redacted"))) return 1;
    char *path=sqlite3_mprintf("/api/mess/event?id=%s&event=%s&format=doc-v1",room,event);
    cJSON *doc=cJSON_GetObjectItemCaseSensitive(item,"document");
    int ok=path && assemble(noc,doc,module,path,NULL,status);
    sqlite3_free(path);
    if (!ok || (size_t)number(doc,"bytes")>*left) return 0;
    *left-=(size_t)number(doc,"bytes");
  }
  int index=0;
  cJSON_ArrayForEach(part,parts) {
    int slot=index++;
    cJSON *doc=cJSON_GetObjectItemCaseSensitive(part,"document");
    if (!floor && slot>=64) return 0;
    if (floor ? !strcmp(str_or(part,"format"),"image") : str(part,"emoji")!=NULL) {
      if (doc || (floor ? (get(part,"data") || get(part,"url") || get(part,"src") || get(part,"bytes")) :
          !cJSON_IsBool(get(part,"available")))) return 0;
      continue;
    }
    if (floor && strcmp(str_or(part,"format"),"document")) return 0;
    char *path=floor ? sqlite3_mprintf("/api/pi-sessions/%s?format=doc-v1&tier=%d&order=desc"
      "%s&line=%lld&card=%u&piece=%d",room,tier,filters,(long long)number(item,"line"),ordinal,slot) :
      sqlite3_mprintf("/api/mess/event?id=%s&event=%s&format=doc-v1&part=%d",room,event,slot);
    int ok=path && assemble(noc,doc,module,path,NULL,status);
    sqlite3_free(path);
    if (!ok || (size_t)number(doc,"bytes")>*left) return 0;
    *left-=(size_t)number(doc,"bytes");
  }
  return 1;
}

// @relation(RF-SW-MESS-DOC-006, scope=line, role=Implementation)
static int tombstone(RFStore *db,const char *room,const char *id)
{
  sqlite3_stmt *s=NULL;
  int removed=sqlite3_prepare_v2(db->db,"SELECT redacted FROM entry_meta WHERE module=1 AND thread=?1 AND id=?2",
      -1,&s,NULL)==SQLITE_OK && sqlite3_bind_text(s,1,room,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_text(s,2,id,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,0);
  sqlite3_finalize(s);
  return removed;
}

/* Redactions outrank unrelated download failures and stale relation rows. */
static int forget_event(RFStore *db,const char *thread,const char *id,int redacted)
{
  if (!mail_sql(db,"DELETE FROM documents WHERE module=1 AND owner=%Q AND id=%Q;"
      "DELETE FROM thread_replies WHERE module=1 AND thread=%Q AND id=%Q;"
      "DELETE FROM noc_assets WHERE room=%Q AND event=%Q",thread,id,thread,id,thread,id)) return 0;
  if (!redacted) return mail_sql(db,"DELETE FROM entries WHERE module=1 AND thread=%Q AND id=%Q",thread,id);
  return mail_sql(db,"UPDATE entries SET body='' WHERE module=1 AND thread=%Q AND id=%Q",thread,id) &&
    rf_store_entry_meta(db,RF_MESS,thread,id,0,1,"","","",0,"","")==SQLITE_OK;
}

static int publish_history(RFStore *db,RFModule module,const char *thread,const char *id,
                           const cJSON *item,int tier)
{
  char scope[32]="";
  if (module==RF_FLOOR) snprintf(scope,sizeof scope,"desc:%d",tier);
  else {
    if (cJSON_IsTrue(get(item,"redacted"))) return forget_event(db,thread,id,1);
    if (!publish_doc(db,module,thread,id,"",-1,"",get(item,"document"),1,"","")) return 0;
  }
  const cJSON *piece;
  int slot=0;
  cJSON_ArrayForEach(piece,get(item,module==RF_FLOOR ? "body" : "parts")) {
    int available=module==RF_FLOOR || cJSON_IsTrue(get(piece,"available"));
    if (!publish_doc(db,module,thread,id,"",slot++,scope,get(piece,"document"),available,"","")) return 0;
  }
  return mail_sql(db,"DELETE FROM documents WHERE module=%d AND owner=%Q AND id=%Q AND slot>=%d",
                  module,thread,id,slot);
}

static int save_reply(RFStore *db,const char *thread,const char *root,const cJSON *item)
{
  const char *id=str(item,"id");
  if (id && tombstone(db,thread,id)) return 1;
  if (!id || !publish_history(db,RF_MESS,thread,id,item,0)) return 0;
  if (cJSON_IsTrue(get(item,"redacted"))) return 1;
  return rf_store_thread_reply(db,RF_MESS,thread,root,id,epoch(number(item,"timestamp")),
    str_or(item,"sender"),str_or(item,"text"))==SQLITE_OK &&
    rf_store_owner(db,thread,root,id,cJSON_IsTrue(get(item,"fromMe")))==SQLITE_OK;
}
