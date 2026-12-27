#ifndef RF_REC_STORE_H
#define RF_REC_STORE_H
/* No network or JSON in the UI. Counts and bounded windows are prepared
 * before draw; only the selected article can own a full document. */
static void fmt_age(char *out,size_t size,int64_t t);
/* Menu roles are explicit: a publisher may also be called History or Unread. */
typedef enum { REC_ALL, REC_UNREAD, REC_HISTORY, REC_FOLDER, REC_FEED } RFRecRole;
typedef struct {
  char id[65],title[RF_TITLE_SIZE],sub[RF_TITLE_SIZE];
  RFRecRole role;
  int unread,divider;
} RFRecRow;
typedef struct {
  RFRecRow rows[RF_PAGE_MAX];
  RFMarkdown document;
  unsigned revision;
  int valid,first,n,automatic,seen,pending,loaded;
  char ref[65],url[2049],details[RF_TITLE_SIZE],status[128],scope_cursor[RF_CURSOR_SIZE];
} RFRecView;
#ifdef RF_NOC_CLIENT
static const char *rec_column(sqlite3_stmt *s,int col)
{
  const unsigned char *value=sqlite3_column_text(s,col);
  return value ? (const char *)value : "";
}
static sqlite3_stmt *rec_query(RFStore *db,const char *query,const char *id)
{
  sqlite3_stmt *s=NULL;
  if (sqlite3_prepare_v2(db->db,query,-1,&s,NULL)!=SQLITE_OK) return NULL;
  if (sqlite3_bind_parameter_count(s)) sqlite3_bind_text(s,1,id,-1,SQLITE_TRANSIENT);
  return s;
}
static int rec_scalar(RFStore *db,const char *query,const char *id)
{
  sqlite3_stmt *s=rec_query(db,query,id);
  int value=s && sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  sqlite3_finalize(s); return value;
}
static const char *rec_filter(const char *scope)
{
  if (!strcmp(scope,"all")) return "active=1";
  if (!strcmp(scope,"unread")) return "active=1 AND seen=0";
  if (!strcmp(scope,"history")) return "active=0";
  return "active=1 AND (source=?1 OR source IN (SELECT source FROM rec_folders WHERE stage=0 AND id=?1))";
}
static int rec_count(RFStore *db,const char *scope)
{
  if (!*scope) return 3+rec_scalar(db,"SELECT (SELECT count(*) FROM rec_sources WHERE stage=0 AND active=1)"
    "+(SELECT count(DISTINCT id) FROM rec_folders WHERE stage=0)",scope);
  char sql[512];
  sqlite3_snprintf(sizeof sql,sql,"SELECT count(*) FROM rec_visible WHERE %s",rec_filter(scope));
  return rec_scalar(db,sql,scope);
}
static int rec_position(RFStore *db,const char *scope,const char *id)
{
  char sql[640];
  sqlite3_snprintf(sizeof sql,sql,"SELECT count(*) FROM rec_visible WHERE %s AND (stamp>(SELECT stamp FROM rec_items "
    "WHERE stage=0 AND id=?2) OR (stamp=(SELECT stamp FROM rec_items WHERE stage=0 AND id=?2) AND id<?2))",rec_filter(scope));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return 0;
  sqlite3_bind_text(s,2,id,-1,SQLITE_TRANSIENT);
  int pos=sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  sqlite3_finalize(s); return pos;
}
static void rec_window(RFStore *db,RFRecView *v,const char *scope,int first)
{
  char sql[2048];
  if (*scope) sqlite3_snprintf(sizeof sql,sql,
    "SELECT id,title,publisher,NOT seen,stamp,summary FROM rec_visible WHERE %s ORDER BY stamp DESC,id LIMIT ?2 OFFSET ?3",rec_filter(scope));
  else sqlite3_snprintf(sizeof sql,sql,
    "WITH RECURSIVE folders AS (SELECT DISTINCT id,title,parent FROM rec_folders WHERE stage=0),"
    "paths(id,path,depth) AS (SELECT id,title,1 FROM folders WHERE parent='' UNION ALL "
    "SELECT f.id,p.path||' / '||f.title,p.depth+1 FROM paths p JOIN folders f ON f.parent=p.id WHERE p.depth<12),"
    "totals AS (SELECT source,count(*) n FROM rec_visible WHERE seen=0 GROUP BY source),"
    "menu(id,title,role,unread,failed) AS (SELECT 'all','All articles',0,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1 "
    "UNION ALL SELECT 'unread','Unread',1,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1 "
    "UNION ALL SELECT 'history','History',2,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=0 "
    "UNION ALL SELECT id,path,3,sum(n),0 FROM rec_folders JOIN paths USING(id) LEFT JOIN totals USING(source) WHERE stage=0 GROUP BY id "
    "UNION ALL SELECT id,title,4,n,failed FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1) "
    /* Compute the first feed before LIMIT/OFFSET, not from a previous cached row. */
    "SELECT *,role=4 AND lag(role) OVER (ORDER BY role,title COLLATE NOCASE,id)<>4 "
    "FROM menu ORDER BY role,title COLLATE NOCASE,id LIMIT ?2 OFFSET ?3");
  v->first=first; v->n=0;
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return;
  sqlite3_bind_int(s,2,RF_PAGE_MAX); sqlite3_bind_int(s,3,first);
  while (v->n<RF_PAGE_MAX && sqlite3_step(s)==SQLITE_ROW) {
    RFRecRow *r=&v->rows[v->n++];
    sqlite3_snprintf(sizeof r->id,r->id,"%s",rec_column(s,0));
    sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",rec_column(s,1));
    r->unread=sqlite3_column_int(s,3);
    if (*scope) {
      char age[32]="";
      fmt_age(age,sizeof age,sqlite3_column_int64(s,4)/1000);
      sqlite3_snprintf(sizeof r->sub,r->sub,"%!.32s · %s  %!.80s",rec_column(s,2),age,rec_column(s,5));
    } else {
      r->role=(RFRecRole)sqlite3_column_int(s,2);
      r->divider=sqlite3_column_int(s,5);
      strcpy(r->sub,sqlite3_column_int(s,4) ? "Feed unavailable" : "");
    }
  }
  sqlite3_finalize(s);
}
#endif
#endif
