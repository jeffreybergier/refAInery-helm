#ifndef RF_REC_STORE_H
#define RF_REC_STORE_H
#include "rec_snapshot.h"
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
  RFRecRow rows[RF_PAGE_MAX];
  RFPodEpisode episode;
  RFPodSettings settings;
  char file_error[128];
  RFMarkdown document;
  RFDocState doc_state;
  char doc_revision[RF_DOC_REV_SIZE];
  unsigned revision;
  RFRecSnapshot snapshot;
  struct { unsigned frame,serial; int run,slot; } painted_art;
  int valid,first,n,automatic,seen,pending,loaded,present,motion_check;
  int page_stale; /* Known version conflict: extend only by replacing the model. */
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
#define REC_NEWS_SOURCE " CROSS JOIN rec_sources s ON s.stage=0 AND s.id=i.source "
typedef enum { NEWS_ACTIVE, NEWS_UNREAD, NEWS_ARCHIVE, NEWS_PLACEMENT } RFNewsScope;
static RFNewsScope rec_news_scope(const char *scope)
{
  if (!strcmp(scope,"all")) return NEWS_ACTIVE;
  if (!strcmp(scope,"unread")) return NEWS_UNREAD;
  if (!strcmp(scope,"history")) return NEWS_ARCHIVE;
  return NEWS_PLACEMENT;
}

/* Start from the committed catalog, not the shared News/Podcast item order.
 * History admits only known News sources; active shared feeds stay mixed.
 * UNION keeps a feed that is also a folder ID from appearing twice. */
static const char *rec_news_sources(RFNewsScope scope)
{
  if (scope==NEWS_ARCHIVE) return "SELECT s.id FROM rec_news_known k CROSS JOIN rec_sources s "
    "ON s.stage=0 AND s.id=k.id WHERE k.stage=0 AND s.active=0";
  if (scope==NEWS_PLACEMENT) return "SELECT s.id FROM (SELECT ?1 AS id UNION "
    "SELECT source FROM rec_folders WHERE stage=0 AND id=?1) f CROSS JOIN rec_sources s "
    "ON s.stage=0 AND s.id=f.id WHERE s.active=1";
  if (scope==NEWS_UNREAD) return "SELECT s.id FROM rec_sources s WHERE s.stage=0 AND s.active=1 "
    "AND EXISTS(SELECT 1 FROM rec_list_totals t WHERE t.source=s.id AND t.seen=0)";
  return "SELECT id FROM rec_sources WHERE stage=0 AND active=1";
}

static const char *rec_news_unread(RFNewsScope scope)
{ return scope==NEWS_UNREAD ? " AND i.seen=0" : ""; }

/* If the entire shared unread index fits in two pages, it is safe to scan
 * it instead of probing read-heavy active sources. Budget by keys, not time. */
static int rec_news_small_unread(RFStore *db)
{
  char sql[128];
  sqlite3_snprintf(sizeof sql,sql,"SELECT coalesce(sum(n),0)<=%d FROM rec_list_totals WHERE seen=0",2*RF_PAGE_MAX);
  return rec_scalar(db,sql,"");
}
/* A plain feed can use one ordered source range. Keep the union for folders
 * (and a possible feed/folder ID collision), not for every feed open. */
static int rec_is_folder(RFStore *db,const char *scope,int podcast)
{
  return rec_scalar(db,podcast ?
    "SELECT EXISTS(SELECT 1 FROM rec_show_folders WHERE stage=0 AND id=?1)" :
    "SELECT EXISTS(SELECT 1 FROM rec_folders WHERE stage=0 AND id=?1)",scope);
}
static int rec_count(RFStore *db,const char *scope)
{
  if (!*scope) return 3+rec_scalar(db,"SELECT (SELECT count(*) FROM rec_sources WHERE stage=0 AND active=1)"
    "+(SELECT count(DISTINCT id) FROM rec_folders WHERE stage=0)",scope);
  RFNewsScope kind=rec_news_scope(scope);
  char sql[640];
  sqlite3_snprintf(sizeof sql,sql,"SELECT sum(i.n) FROM (%s) s CROSS JOIN rec_list_totals i ON i.source=s.id%s",
    rec_news_sources(kind),rec_news_unread(kind));
  return rec_scalar(db,sql,scope);
}
static int rec_position(RFStore *db,const char *scope,const char *id)
{
  RFNewsScope kind=rec_news_scope(scope);
  const char *unread=rec_news_unread(kind);
  char sql[896];
  if (kind==NEWS_UNREAD && rec_news_small_unread(db)) sqlite3_snprintf(sizeof sql,sql,
    "SELECT count(*) FROM rec_list_keys a CROSS JOIN rec_list_keys i INDEXED BY rec_list_seen" REC_NEWS_SOURCE
    "WHERE a.id=?2 AND s.active=1 AND i.seen=0 AND (i.date_key,i.id)<(a.date_key,a.id)");
  /* Bound both index ranges explicitly; a correlated tuple comparison can
   * scan every later ID in a tie even when the anchor is at the top. */
  else sqlite3_snprintf(sizeof sql,sql,"SELECT sum("
    "(SELECT count(*) FROM rec_list_keys i INDEXED BY rec_list_source_date "
      "WHERE i.source=s.id%s AND i.date_key<a.date_key)+"
    "(SELECT count(*) FROM rec_list_keys i INDEXED BY rec_list_source_date "
      "WHERE i.source=s.id%s AND i.date_key=a.date_key AND i.id<a.id)"
    ") FROM rec_list_keys a CROSS JOIN (%s) s WHERE a.id=?2",unread,unread,rec_news_sources(kind));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return 0;
  sqlite3_bind_text(s,2,id,-1,SQLITE_TRANSIENT);
  int pos=sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : 0;
  sqlite3_finalize(s); return pos;
}
/* Adjacent pages overlap. Seek inclusively from the known first (or last,
 * in reverse) row in rec_order. Only a disjoint jump needs OFFSET. */
typedef struct { int direction; int64_t stamp,tie; char id[65]; } RFRecSeek;
#include "rec_news_page.h"
static int rec_fetch(RFStore *db,RFRecRow *rows,int limit,const char *scope,int first,RFRecSeek seek)
{
  char sql[3072];
  if (*scope) rec_news_page_sql(db,sql,sizeof sql,scope,first,seek.direction);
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
static inline const char *rec_collection_status(RFStore *db,int podcast)
{
  sqlite3_stmt *s=rec_query(db,podcast ?
    "SELECT status FROM rec_pod_state WHERE stage=0" : "SELECT status FROM rec_state WHERE stage=0","");
  const char *status=s && sqlite3_step(s)==SQLITE_ROW ? rec_column(s,0) : "";
  const char *message=!strcmp(status,"invalid") ? "Invalid OPML · Last good subscriptions retained" :
    !strcmp(status,"setup") ? (podcast ? "Add rec/podcasts.opml to get started" :
      "Add rec/subscriptions.opml to get started") : !*status ? "Waiting for subscriptions…" : "";
  sqlite3_finalize(s);
  return message;
}

static inline void rec_window(RFStore *db,RFRecView *v,const char *scope,int first,int limit)
{
  v->first=first;
  v->n=rec_collection_fetch(db,v->rows,limit,scope,first,(RFRecSeek){0},v->podcast);
  if (v->n<0) v->n=0;
}
#endif
#endif
