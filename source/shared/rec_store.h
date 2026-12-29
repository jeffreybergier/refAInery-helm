#ifndef RF_REC_STORE_H
#define RF_REC_STORE_H
/* No network or JSON in the UI. Counts and bounded windows are prepared
 * before draw; only the selected article can own a full document. */
static void fmt_age(char *out,size_t size,int64_t t);
/* Menu roles are explicit: a publisher may also be called History or Unread. */
typedef enum { REC_ALL, REC_UNREAD, REC_HISTORY, REC_FOLDER, REC_FEED,
               REC_UP_NEXT, REC_PROGRESS, REC_DOWNLOADED, REC_PLAYED, REC_SETTINGS } RFRecRole;
typedef enum { POD_NO_AUDIO, POD_NOT_SAVED, POD_PENDING, POD_READY, POD_CHECKING, POD_FAILED, POD_STREAM } RFPodFile;
typedef struct {
  int64_t duration,position,listened;
  char artwork[65];
  RFPodFile file;
  int retained;
} RFPodEpisode;
typedef struct {
  int64_t usage,available;
  int ready,wifi,allow_other,persisted,failed;
  char error[128];
} RFPodSettings;
typedef struct {
  char id[65],title[RF_TITLE_SIZE],sub[RF_TITLE_SIZE];
  RFRecRole role;
  int unread,divider;
  int64_t stamp,order,tie;
  RFPodEpisode episode;
} RFRecRow;
typedef struct {
  char cursor[RF_CURSOR_SIZE];
  sqlite3_int64 pending,downloaded;
  int valid;
} RFRecSnapshot;
typedef struct {
  RFRecRow rows[RF_PAGE_MAX];
  RFPodEpisode episode;
  RFPodSettings settings;
  char file_error[128];
  RFMarkdown document;
  RFDocState doc_state;
  unsigned revision;
  int page_version;
  RFRecSnapshot snapshot;
  int valid,first,n,automatic,seen,pending,loaded,present;
  int podcast; /* Collection identity, inherited by scope and notes panes. */
  char playlist[65]; /* Episode notes opened from a list, not a standalone link. */
  char ref[65],url[2049],details[RF_TITLE_SIZE],status[128];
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
static int rec_version_counter(RFStore *db,const char *query,sqlite3_int64 *version)
{
  sqlite3_stmt *s=rec_query(db,query,"");
  int ok=s && sqlite3_step(s)==SQLITE_ROW;
  if (ok) *version=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return ok;
}

static int rec_downloaded_version(RFStore *db,sqlite3_int64 *version)
{
  /* The device lane may not have initialized storage yet. */
  sqlite3_stmt *s=rec_query(db,"SELECT 1 FROM sqlite_master WHERE name='podcast_ready_version' AND type='table'","");
  int rc=s ? sqlite3_step(s) : SQLITE_ERROR;
  sqlite3_finalize(s);
  return rc==SQLITE_ROW ? rec_version_counter(db,"SELECT version FROM podcast_ready_version",version) : rc==SQLITE_DONE;
}

/* Read with the counts or page, in the same transaction. Unlike a connection's
 * data_version, these values can be compared across the UI and list worker. */
static RFRecSnapshot rec_page_snapshot(RFStore *db,const char *scope,int podcast)
{
  RFRecSnapshot version={0};
  int uses_downloads=podcast && (!*scope || !strcmp(scope,"downloaded"));
  if (rf_store_cursor_get(db,RF_REC,version.cursor)!=SQLITE_OK) version.cursor[0]=0;
  else version.valid=rec_version_counter(db,"SELECT version FROM rec_list_pending_version",&version.pending) &&
    (!uses_downloads || rec_downloaded_version(db,&version.downloaded));
  return version;
}
#define REC_NEWS_SOURCE " CROSS JOIN rec_sources s ON s.stage=0 AND s.id=i.source "
static const char *rec_filter(const char *scope)
{
  if (!strcmp(scope,"all")) return "s.active=1";
  if (!strcmp(scope,"unread")) return "s.active=1 AND i.seen=0";
  if (!strcmp(scope,"history")) return "s.active=0 AND i.source IN (SELECT id FROM rec_news_known WHERE stage=0)";
  return "s.active=1 AND i.source IN (SELECT ?1 UNION SELECT source FROM rec_folders WHERE stage=0 AND id=?1)";
}
/* A plain feed can use one ordered source range. Keep the union for folders
 * (and a possible feed/folder ID collision), not for every feed open. */
static int rec_is_folder(RFStore *db,const char *scope,int podcast)
{
  return rec_scalar(db,podcast ?
    "SELECT EXISTS(SELECT 1 FROM rec_show_folders WHERE stage=0 AND id=?1)" :
    "SELECT EXISTS(SELECT 1 FROM rec_folders WHERE stage=0 AND id=?1)",scope);
}
static const char *rec_news_keys_filter(RFStore *db,const char *scope)
{
  if (strcmp(scope,"all") && strcmp(scope,"unread") && strcmp(scope,"history") && !rec_is_folder(db,scope,0))
    return "s.active=1 AND i.source=?1";
  return rec_filter(scope);
}
static int rec_count(RFStore *db,const char *scope)
{
  if (!*scope) return 3+rec_scalar(db,"SELECT (SELECT count(*) FROM rec_sources WHERE stage=0 AND active=1)"
    "+(SELECT count(DISTINCT id) FROM rec_folders WHERE stage=0)",scope);
  char sql[512];
  sqlite3_snprintf(sizeof sql,sql,"SELECT sum(i.n) FROM rec_list_totals i" REC_NEWS_SOURCE "WHERE %s",rec_filter(scope));
  return rec_scalar(db,sql,scope);
}
static int rec_position(RFStore *db,const char *scope,const char *id)
{
  char sql[640];
  sqlite3_snprintf(sizeof sql,sql,"SELECT count(*) FROM rec_list_keys a CROSS JOIN rec_list_keys i" REC_NEWS_SOURCE
    "WHERE a.id=?2 AND %s AND (i.date_key,i.id)<(a.date_key,a.id)",rec_news_keys_filter(db,scope));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return 0;
  sqlite3_bind_text(s,2,id,-1,SQLITE_TRANSIENT);
  int pos=sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  sqlite3_finalize(s); return pos;
}
/* Adjacent pages overlap. Seek inclusively from the known first (or last,
 * in reverse) row in rec_order. Only a disjoint jump needs OFFSET. */
typedef struct { int direction; int64_t stamp,tie; char id[65]; } RFRecSeek;
static int rec_fetch(RFStore *db,RFRecRow *rows,int limit,const char *scope,int first,RFRecSeek seek)
{
  char sql[2048];
  if (*scope) sqlite3_snprintf(sizeof sql,sql,
    "SELECT i.id,b.title,s.title,NOT i.seen,i.stamp,b.summary,i.date_key FROM rec_list_keys i" REC_NEWS_SOURCE
    "CROSS JOIN rec_items b ON b.stage=0 AND b.id=i.id WHERE %s %s ORDER BY %s LIMIT ?2 OFFSET ?3",
    rec_news_keys_filter(db,scope),seek.direction>0 ? "AND (i.date_key,i.id)>=(?4,?5)" :
    seek.direction<0 ? "AND (i.date_key,i.id)<=(?4,?5)" : "",
    seek.direction<0 ? "i.date_key DESC,i.id DESC" : "i.date_key,i.id");
  else sqlite3_snprintf(sizeof sql,sql,
    "WITH RECURSIVE folders AS (SELECT DISTINCT id,title,parent FROM rec_folders WHERE stage=0),"
    "paths(id,path,depth) AS (SELECT id,title,1 FROM folders WHERE parent='' UNION ALL "
    "SELECT f.id,p.path||' / '||f.title,p.depth+1 FROM paths p JOIN folders f ON f.parent=p.id WHERE p.depth<12),"
    "totals AS (SELECT source,sum(n) n FROM rec_list_totals WHERE seen=0 GROUP BY source),"
    "menu(id,title,role,unread,failed) AS (SELECT 'all','All articles',0,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1 "
    "UNION ALL SELECT 'unread','Unread',1,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1 "
    "UNION ALL SELECT 'history','History',2,sum(n),0 FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=0 "
      "AND id IN (SELECT id FROM rec_news_known WHERE stage=0) "
    "UNION ALL SELECT id,path,3,sum(n),0 FROM rec_folders JOIN paths USING(id) LEFT JOIN totals USING(source) WHERE stage=0 GROUP BY id "
    "UNION ALL SELECT id,title,4,n,failed FROM rec_sources LEFT JOIN totals ON source=id WHERE stage=0 AND active=1) "
    /* Compute the first feed before LIMIT/OFFSET, not from a previous cached row. */
    "SELECT *,role=4 AND lag(role) OVER (ORDER BY role,title COLLATE NOCASE,id)<>4 "
    "FROM menu ORDER BY role,title COLLATE NOCASE,id LIMIT ?2 OFFSET ?3");
  int n=0,rc=SQLITE_DONE;
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return -1;
  sqlite3_bind_int(s,2,limit); sqlite3_bind_int(s,3,seek.direction ? 0 : first);
  if (seek.direction) {
    sqlite3_bind_int64(s,4,seek.stamp);
    sqlite3_bind_text(s,5,seek.id,-1,SQLITE_STATIC);
  }
  while (n<limit && (rc=sqlite3_step(s))==SQLITE_ROW) {
    RFRecRow *r=&rows[seek.direction<0 ? limit-1-n : n];
    ++n;
    sqlite3_snprintf(sizeof r->id,r->id,"%s",rec_column(s,0));
    sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",rec_column(s,1));
    r->unread=sqlite3_column_int(s,3);
    if (*scope) {
      char age[32]="";
      r->stamp=sqlite3_column_int64(s,4);
      r->order=sqlite3_column_int64(s,6);
      r->tie=0;
      fmt_age(age,sizeof age,r->stamp/1000);
      sqlite3_snprintf(sizeof r->sub,r->sub,"%!.32s · %s  %!.80s",rec_column(s,2),age,rec_column(s,5));
    } else {
      r->role=(RFRecRole)sqlite3_column_int(s,2);
      r->divider=sqlite3_column_int(s,5);
      strcpy(r->sub,sqlite3_column_int(s,4) ? "Feed unavailable" : "");
    }
  }
  sqlite3_finalize(s);
  if (seek.direction<0 && n!=limit) return -1;
  return rc==SQLITE_DONE || n==limit ? n : -1;
}
#include "rec_podcast_store.h"
static inline void rec_window(RFStore *db,RFRecView *v,const char *scope,int first,int limit)
{
  v->first=first;
  v->n=rec_collection_fetch(db,v->rows,limit,scope,first,(RFRecSeek){0},v->podcast);
  if (v->n<0) v->n=0;
}
#endif
#endif
