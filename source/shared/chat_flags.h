/* Included by store.c. Batch the visible anchors into one indexed window query. */
static void flag_rows(RFStore *db, RFModule module, const char *thread, const char *root,
                      const RFEntry *entries, size_t n, RFChatFlag *flags, sqlite3_str *names)
{
  sqlite3_stmt *q=NULL;
  memset(flags,0,n*sizeof *flags);
  if (!n || n>RF_PAGE_MAX) return;
  char sql[2048]="WITH page(i,owner,anchor) AS (VALUES ";
  size_t used=strlen(sql);
  for (size_t i=0;i<n;i++) used+=(size_t)snprintf(sql+used,sizeof sql-used,"%s(%d,?,?)",i ? "," : "",(int)i);
  const char *tail=") SELECT i,reader,name,grouped FROM page CROSS JOIN chat_flags ON module=? AND thread=owner "
    "AND event=anchor AND (scope='' OR scope=?) UNION ALL SELECT i,'','',0 FROM page CROSS JOIN threads "
    "ON ?=1 AND module=1 AND id=owner AND coalesce(nullif(receipt_event,''),synced_event)=anchor ORDER BY 1,2";
  if (strlen(tail)>=sizeof sql-used) return;
  strcpy(sql+used,tail);
  if (sqlite3_prepare_v2(db->db,sql,-1,&q,NULL)!=SQLITE_OK) return;
  sqlite3_bind_int(q,(int)n*2+1,module);
  BIND_TEXT(q,(int)n*2+2,*root ? root : "main");
  sqlite3_bind_int(q,(int)n*2+3,module);
  for (size_t i=0;i<n;i++) {
    const RFEntry *e=entries+i;
    if (e->redacted || !*e->id) continue;
    char card[64];
    if (module==RF_FLOOR) {
      if (*e->part && !strstr(e->part,":0")) continue;
      snprintf(card,sizeof card,"%lld:%s",(long long)e->key.time,e->card);
    }
    BIND_TEXT(q,(int)i*2+1,module==RF_FLOOR && *e->origin ? e->origin : thread);
    sqlite3_bind_text(q,(int)i*2+2,module==RF_FLOOR ? card : e->id,-1,SQLITE_TRANSIENT);
  }
  char previous[RF_TITLE_SIZE]="";
  int last=-1;
  while (sqlite3_step(q)==SQLITE_ROW) {
      int index=sqlite3_column_int(q,0);
      RFChatFlag *f=flags+index;
      if (last!=index) { last=index; previous[0]=0; }
      const char *reader=(const char *)sqlite3_column_text(q,1), *name=(const char *)sqlite3_column_text(q,2);
      if (!reader || !name) continue;
      if (!*reader) { f->seen=1; continue; }
      if (!strcmp(previous,reader)) continue;
      snprintf(previous,sizeof previous,"%s",reader);
      f->grouped |= sqlite3_column_int(q,3) || f->count>0;
      if (names) sqlite3_str_appendf(names,"%s\n%s\n\n",name,reader);
      int slot=f->count++;
      if (slot>=RF_BADGES) continue;
      unsigned hash=5381;
      for (const unsigned char *c=(const unsigned char *)reader;*c;c++) hash=hash*33u+*c;
      f->colors[slot]=hash;
      snprintf(f->names[slot],RF_TITLE_SIZE,"%s",*name ? name : reader);
      for (int j=0;j<slot;j++) if (!strcmp(f->names[j],f->names[slot]))
        snprintf(f->names[slot],RF_TITLE_SIZE,"#%d %.480s",slot+1,name);
  }
  sqlite3_finalize(q);
}

void rf_chat_flags(RFStore *db,RFModule m,const char *thread,const char *root,const RFEntry *rows,size_t n,RFChatFlag *flags)
{
  flag_rows(db,m,thread,root,rows,n,flags,NULL);
}

char *rf_chat_readers(RFStore *db,RFModule m,const char *thread,const char *root,const RFEntry *entry)
{
  RFChatFlag f;
  sqlite3_str *list=sqlite3_str_new(db->db);
  sqlite3_str_appendall(list,m==RF_FLOOR ? "In context\n\n" : "Read by\n\n");
  flag_rows(db,m,thread,root,entry,1,&f,list);
  char *text=sqlite3_str_finish(list);
  if (!f.count) { sqlite3_free(text); return NULL; }
  return text;
}

int rf_chat_read_token(RFStore *db,const char *key,char token[44])
{
  sqlite3_stmt *q=NULL;
  token[0]=0;
  int ok=sqlite3_prepare_v2(db->db,"SELECT token FROM chat_heads WHERE module=2 AND thread=?1",-1,&q,NULL)==SQLITE_OK &&
    BIND_TEXT(q,1,key)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW && copy_column(q,0,token,44)==SQLITE_OK &&
    strspn(token,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==43;
  sqlite3_finalize(q);
  return ok;
}
