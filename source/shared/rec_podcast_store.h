#ifndef RF_REC_PODCAST_STORE_H
#define RF_REC_PODCAST_STORE_H
/* Included by rec_store.h. Read the committed projection and its outbox
 * overlays; the REC/media workers own all schema, files and transport. */
// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static const struct { const char *id,*title; RFRecRole role; } rec_podcast_menu[]={
  {"up-next","Up Next",REC_UP_NEXT}, {"in-progress","In Progress",REC_PROGRESS},
  {"all","All",REC_ALL}
};

static inline const char *rec_podcast_title(const char *scope)
{
  for (size_t i=0;i<SDL_arraysize(rec_podcast_menu);++i)
    if (!strcmp(scope,rec_podcast_menu[i].id)) return rec_podcast_menu[i].title;
  return NULL;
}

#include "rec_podcast_policy.h"
#define REC_POD_POSITION "CASE WHEN " REC_POD_RESUMABLE " THEN p.position ELSE 0 END"
#define REC_POD_SHOW " CROSS JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.known=1 "
#define REC_POD_SOURCES REC_NEWS_SOURCE REC_POD_SHOW

static const char *rec_podcast_filter(RFStore *db,const char *scope)
{
  if (!strcmp(scope,"up-next") || !strcmp(scope,"unplayed")) return "h.active=1 AND i.seen=0";
  if (!strcmp(scope,"in-progress")) return "h.active=1 AND i.progress=1 AND i.seen=0";
  if (!strcmp(scope,"downloaded")) return "f.state='ready'";
  /* Keep removed shows accessible even if they were never listened to.
   * A read flag alone is not listening history: it belongs in Played. */
  if (!strcmp(scope,"history")) return "(h.active=0 OR i.history>0)";
  if (!strcmp(scope,"played")) return "i.seen=1";
  if (!strcmp(scope,"all")) return "h.active=1";
  if (!rec_is_folder(db,scope,1)) return "h.active=1 AND i.source=?1";
  /* Replication includes ancestors as placements; IN deduplicates a show. */
  return "h.active=1 AND i.source IN (SELECT ?1 UNION SELECT source FROM rec_show_folders WHERE stage=0 AND id=?1)";
}

#define REC_POD_META " LEFT JOIN rec_podcasts p ON p.stage=0 AND p.id=i.id "
#define REC_POD_FIELDS "coalesce(p.ref,''),p.artwork,p.duration," REC_POD_POSITION ",p.listened,f.state,f.error," \
  "h.active=1 AND ((b.read=0 AND p.eligible=1) OR p.expires>(julianday('now')-2440587.5)*86400000)"
#define REC_READY_FILES " FROM podcast_files f CROSS JOIN rec_podcasts p ON p.stage=0 AND p.id=f.id AND p.ref=f.ref " \
  "CROSS JOIN rec_list_keys i ON i.id=f.id" REC_POD_SOURCES

static int rec_podcast_has_files(RFStore *db)
{
  return rec_scalar(db,"SELECT EXISTS(SELECT 1 FROM sqlite_master WHERE type='table' AND name='podcast_files')","");
}

static const char *rec_podcast_files(RFStore *db)
{
  /* Until the worker opens device storage, notes and lists still work. */
  return rec_podcast_has_files(db) ? " LEFT JOIN podcast_files f ON f.id=i.id AND f.ref=p.ref " :
    " LEFT JOIN (SELECT NULL AS state,NULL AS error) f ON 0 ";
}

static int rec_downloaded_count(RFStore *db,int unread)
{
  if (!rec_podcast_has_files(db)) return 0;
  return rec_scalar(db,unread ? "SELECT count(*)" REC_READY_FILES "WHERE f.state='ready' AND i.seen=0" :
    "SELECT count(*)" REC_READY_FILES "WHERE f.state='ready'","");
}

static void rec_podcast_episode(sqlite3_stmt *s,int col,RFPodEpisode *p)
{
  const char *state=rec_column(s,col+5);
  *p=(RFPodEpisode){.duration=sqlite3_column_int64(s,col+2),.position=sqlite3_column_int64(s,col+3),
    .listened=sqlite3_column_int64(s,col+4),.retained=sqlite3_column_int(s,col+7),
    .file=!*rec_column(s,col) ? POD_NO_AUDIO : !strcmp(state,"ready") ? POD_READY :
    !strcmp(state,"pending") ? POD_PENDING : !strcmp(state,"failed") ? POD_FAILED :
    !strcmp(state,"stream") || !strcmp(state,"temporary") ? POD_STREAM : POD_NOT_SAVED};
  sqlite3_snprintf(sizeof p->artwork,p->artwork,"%s",rec_column(s,col+1));
}

static inline int rec_collection_count(RFStore *db,const char *scope,int podcast)
{
  if (!podcast) return rec_count(db,scope);
  if (!*scope) return SDL_arraysize(rec_podcast_menu)+rec_scalar(db,
    "SELECT (SELECT count(*) FROM rec_shows WHERE stage=0 AND active=1)"
    "+(SELECT count(DISTINCT id) FROM rec_show_folders WHERE stage=0)",scope);
  if (!strcmp(scope,"downloaded")) return rec_downloaded_count(db,0);
  char sql[1024];
  sqlite3_snprintf(sizeof sql,sql,"SELECT sum(i.n) FROM rec_list_totals i" REC_POD_SOURCES "WHERE %s",
    !strcmp(scope,"history") ? "(h.active=0 OR i.listened=1)" : rec_podcast_filter(db,scope));
  return rec_scalar(db,sql,scope);
}

/* Compute both toolbar counts in one pass over the same versioned buckets. */
static inline int rec_list_summary(RFStore *db,const char *scope,int podcast,int *unread)
{
  *unread=0;
  if (!*scope || !strcmp(scope,"history") || (podcast && !strcmp(scope,"downloaded")))
    return rec_collection_count(db,scope,podcast);
  if ((!podcast && !strcmp(scope,"unread")) || (podcast && (rec_active_unplayed(scope) || !strcmp(scope,"in-progress"))))
    return *unread=rec_collection_count(db,scope,podcast);
  char sql[1024];
  if (podcast) sqlite3_snprintf(sizeof sql,sql,
    "SELECT sum(i.n),sum(i.n*(i.seen=0)) FROM rec_list_totals i" REC_POD_SOURCES "WHERE %s",rec_podcast_filter(db,scope));
  else sqlite3_snprintf(sizeof sql,sql,
    "SELECT sum(i.n),sum(i.n*(i.seen=0)) FROM (%s) s CROSS JOIN rec_list_totals i ON i.source=s.id",
    rec_news_sources(rec_news_scope(scope)));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  int count=0;
  if (s && sqlite3_step(s)==SQLITE_ROW) { count=sqlite3_column_int(s,0); *unread=sqlite3_column_int(s,1); }
  sqlite3_finalize(s);
  return count;
}

/* One total order per scope. Only history ranks actual listening above
 * publication date. Up Next reverses the primary key for oldest first;
 * ID breaks equal dates consistently in paging, anchoring and playback. */
static const char *rec_podcast_order(const char *scope,int reverse)
{
  if (!strcmp(scope,"up-next")) return reverse ? "i.stamp DESC,i.id DESC" : "i.stamp,i.id";
  if (!strcmp(scope,"history")) return reverse ? "i.history_key DESC,i.date_key DESC,i.id DESC" :
    "i.history_key,i.date_key,i.id";
  return reverse ? "i.date_key DESC,i.id DESC" : "i.date_key,i.id";
}

static const char *rec_podcast_key(const char *scope)
{
  return !strcmp(scope,"history") ? "i.history_key" : !strcmp(scope,"up-next") ? "i.stamp" : "i.date_key";
}

static const char *rec_podcast_keys(const char *scope)
{
  if (!strcmp(scope,"downloaded")) return REC_READY_FILES;
  /* The seen/date_key index cannot provide the Up Next order. Avoid a
   * planner choice that walks and sorts the whole unread archive. */
  if (!strcmp(scope,"up-next")) return " FROM rec_list_keys i INDEXED BY rec_list_up_next" REC_POD_SOURCES;
  return " FROM rec_list_keys i" REC_POD_SOURCES;
}

static inline int rec_collection_position(RFStore *db,const char *scope,const char *id,int podcast)
{
  if (!podcast) return rec_position(db,scope,id);
  char sql[2048];
  int downloaded=!strcmp(scope,"downloaded");
  if (downloaded && !rec_podcast_has_files(db)) return -1;
  const char *from=rec_podcast_keys(scope),*key=rec_podcast_key(scope),*filter=rec_podcast_filter(db,scope);
  const char *anchor_from=downloaded ? REC_READY_FILES : " FROM rec_list_keys i" REC_POD_SOURCES;
  const char *rank=!strcmp(scope,"history") ? "(i.history_key,i.date_key,i.id)<(a.pos,a.tie,?2)" : NULL;
  char boundary[96];
  sqlite3_snprintf(sizeof boundary,boundary,"(%s,i.id)<(a.pos,?2)",key);
  sqlite3_snprintf(sizeof sql,sql,"SELECT (SELECT count(*)%s WHERE (%s) AND %s) "
    "FROM (SELECT %s AS pos,i.date_key AS tie%s WHERE i.id=?2 AND (%s)) a",
    from,filter,rank ? rank : boundary,key,anchor_from,filter);
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return -1;
  sqlite3_bind_text(s,2,id,-1,SQLITE_TRANSIENT);
  int pos=sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : -1;
  sqlite3_finalize(s); return pos;
}

static int rec_podcast_menu_fetch(RFStore *db,RFRecRow *rows,int limit,int first)
{
  int n=0;
  int unread[SDL_arraysize(rec_podcast_menu)]={0};
  if (first<(int)SDL_arraysize(rec_podcast_menu)-1) {
    /* Menu badges are unread subsets, not the counts of the destination lists. */
    sqlite3_stmt *s=rec_query(db,"SELECT sum(n*h.active),sum(n*h.active*i.progress) "
      "FROM rec_list_totals i" REC_POD_SOURCES "WHERE i.seen=0","");
    if (!s) return -1;
    if (sqlite3_step(s)==SQLITE_ROW) for (int i=0;i<(int)SDL_arraysize(rec_podcast_menu)-1;++i)
      unread[i]=sqlite3_column_int(s,i);
    sqlite3_finalize(s);
  }
  for (;n<limit && first+n<(int)SDL_arraysize(rec_podcast_menu);++n) {
    int i=first+n;
    RFRecRow *r=&rows[n];
    *r=(RFRecRow){.role=rec_podcast_menu[i].role,.unread=unread[i]};
    strcpy(r->id,rec_podcast_menu[i].id);
    strcpy(r->title,rec_podcast_menu[i].title);
  }
  if (n==limit) return n;
  sqlite3_stmt *s=rec_query(db,
    "WITH RECURSIVE folders AS (SELECT DISTINCT id,title,parent FROM rec_show_folders WHERE stage=0),"
    "paths(id,path,depth) AS (SELECT id,title,1 FROM folders WHERE parent='' UNION ALL "
      "SELECT f.id,p.path||' / '||f.title,p.depth+1 FROM paths p JOIN folders f ON f.parent=p.id WHERE p.depth<12),"
    "totals AS (SELECT i.source,sum(i.n) n FROM rec_list_totals i" REC_NEWS_SOURCE
      "JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.active=1 WHERE i.seen=0 GROUP BY i.source),"
    "menu(id,title,role,unread,failed) AS ("
      "SELECT f.id,path,0,sum(n),0 FROM rec_show_folders f JOIN paths USING(id) LEFT JOIN totals USING(source) "
        "WHERE f.stage=0 GROUP BY f.id UNION ALL "
      "SELECT h.id,h.title,1,n,s.failed FROM rec_shows h LEFT JOIN totals ON source=h.id "
        "LEFT JOIN rec_sources s ON s.stage=0 AND s.id=h.id WHERE h.stage=0 AND h.active=1) "
    "SELECT *,lag(role) OVER (ORDER BY role,title COLLATE NOCASE,id) IS NOT role "
    "FROM menu ORDER BY role,title COLLATE NOCASE,id LIMIT ?1 OFFSET ?2","");
  if (!s) return -1;
  sqlite3_bind_int(s,1,limit-n);
  sqlite3_bind_int(s,2,SDL_max(0,first+n-(int)SDL_arraysize(rec_podcast_menu)));
  while (n<limit && sqlite3_step(s)==SQLITE_ROW) {
    RFRecRow *r=&rows[n++];
    *r=(RFRecRow){.role=sqlite3_column_int(s,2) ? REC_FEED : REC_FOLDER,
      .unread=sqlite3_column_int(s,3),.divider=sqlite3_column_int(s,5)};
    sqlite3_snprintf(sizeof r->id,r->id,"%s",rec_column(s,0));
    sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",rec_column(s,1));
    if (sqlite3_column_int(s,4)) strcpy(r->sub,"Show unavailable");
  }
  sqlite3_finalize(s);
  return n;
}

/* Removed shows can own the entire newest end of the global date index.
 * Seek inclusively to the first active head in the same read snapshot.
 * Fall back to the original scan for legacy NULL dates and old caches. */
static void rec_podcast_start(RFStore *db,RFRecSeek *seek)
{
  if (sqlite3_get_autocommit(db->db)) return;
  sqlite3_stmt *s=rec_query(db,"SELECT i.date_key,i.id FROM rec_list_heads i" REC_POD_SOURCES
    "WHERE h.active=1 ORDER BY i.date_key,i.id LIMIT 1","");
  if (s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_type(s,0)==SQLITE_INTEGER &&
      sqlite3_column_bytes(s,1)>0 && sqlite3_column_bytes(s,1)<(int)sizeof seek->id) {
    seek->stamp=sqlite3_column_int64(s,0);
    sqlite3_snprintf(sizeof seek->id,seek->id,"%s",rec_column(s,1));
    seek->direction=1;
  }
  sqlite3_finalize(s);
}

static inline int rec_collection_fetch(RFStore *db,RFRecRow *rows,int limit,const char *scope,int first,RFRecSeek seek,int podcast)
{
  if (!podcast) return rec_fetch(db,rows,limit,scope,first,seek);
  if (!*scope) return rec_podcast_menu_fetch(db,rows,limit,first);
  int downloaded=!strcmp(scope,"downloaded"),history=!strcmp(scope,"history");
  if (downloaded && !rec_podcast_has_files(db)) return seek.direction<0 ? -1 : 0;
  const char *from=rec_podcast_keys(scope);
  const char *meta=downloaded ? "" : REC_POD_META, *files=downloaded ? "" : rec_podcast_files(db);
  if (!seek.direction && !first && !strcmp(scope,"all")) rec_podcast_start(db,&seek);
  const char *cmp=seek.direction>0 ? ">=" : "<=";
  char sql[2048],boundary[128]="";
  const char *key=rec_podcast_key(scope);
  if (seek.direction) sqlite3_snprintf(sizeof boundary,boundary,"AND (%s,%si.id)%s(?4,%s?6)",key,
    history ? "i.date_key," : "",cmp,history ? "?5," : "");
  sqlite3_snprintf(sizeof sql,sql,"SELECT i.id,b.title,h.title,i.seen,i.stamp,%s,i.date_key," REC_POD_FIELDS
    "%s CROSS JOIN rec_items b ON b.stage=0 AND b.id=i.id %s%s WHERE (%s) %s ORDER BY %s LIMIT ?2 OFFSET ?3",
    key,from,meta,files,rec_podcast_filter(db,scope),boundary,rec_podcast_order(scope,seek.direction<0));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return -1;
  sqlite3_bind_int(s,2,limit);
  sqlite3_bind_int(s,3,seek.direction ? 0 : first);
  if (seek.direction) {
    sqlite3_bind_int64(s,4,seek.stamp);
    sqlite3_bind_int64(s,5,seek.tie);
    sqlite3_bind_text(s,6,seek.id,-1,SQLITE_STATIC);
  }
  int n=0,rc=SQLITE_DONE;
  while (n<limit && (rc=sqlite3_step(s))==SQLITE_ROW) {
    RFRecRow *r=&rows[seek.direction<0 ? limit-1-n : n];
    ++n;
    *r=(RFRecRow){.unread=!sqlite3_column_int(s,3),.stamp=sqlite3_column_int64(s,4),.order=sqlite3_column_int64(s,5)};
    r->tie=sqlite3_column_int64(s,6);
    sqlite3_snprintf(sizeof r->id,r->id,"%s",rec_column(s,0));
    sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",rec_column(s,1));
    char age[32]; fmt_age(age,sizeof age,r->stamp/1000);
    sqlite3_snprintf(sizeof r->sub,r->sub,"%!.48s · %s",rec_column(s,2),age);
    rec_podcast_episode(s,7,&r->episode);
  }
  sqlite3_finalize(s);
  if (seek.direction<0 && n!=limit) return -1;
  return rc==SQLITE_DONE || n==limit ? n : -1;
}

// @relation(RF-SW-HELM-POD-001, scope=range_end)
#ifdef RF_HELM_MEDIA
// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static void rec_podcast_selected(RFStore *db,RFRecView *v,const char *id)
{
  char sql[2048];
  sqlite3_snprintf(sizeof sql,sql,"SELECT " REC_POD_FIELDS " FROM rec_list_keys i" REC_POD_SOURCES REC_POD_META
    "CROSS JOIN rec_items b ON b.stage=0 AND b.id=i.id %s WHERE i.id=?1",rec_podcast_files(db));
  sqlite3_stmt *s=rec_query(db,sql,id);
  v->episode=(RFPodEpisode){0};
  v->file_error[0]=0;
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    rec_podcast_episode(s,0,&v->episode);
    sqlite3_snprintf(sizeof v->file_error,v->file_error,"%!.120s",rec_column(s,6));
  }
  sqlite3_finalize(s);
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
static inline void rec_podcast_settings(RFStore *db,RFPodSettings *p)
{
  *p=(RFPodSettings){.wifi=-1,.available=-1};
  /* An existing settings row is usable even if an older cache never
   * finished creating its file index. Do not prepare SQL against that index. */
  int tables=rec_scalar(db,"SELECT 1+EXISTS(SELECT 1 FROM sqlite_master WHERE type='table' AND name='podcast_files') "
    "FROM sqlite_master WHERE type='table' AND name='podcast_settings'","");
  if (!tables) return;
  char query[256];
  sqlite3_snprintf(sizeof query,query,"SELECT allow_other,wifi,usage,available,persisted,error,%s "
    "FROM podcast_settings WHERE singleton=1",tables==2 ? "(SELECT count(*) FROM podcast_files WHERE state='failed')" : "0");
  sqlite3_stmt *s=rec_query(db,query,"");
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    p->ready=1;
    p->allow_other=sqlite3_column_int(s,0); p->wifi=sqlite3_column_int(s,1);
    p->usage=sqlite3_column_int64(s,2);
    if (sqlite3_column_type(s,3)!=SQLITE_NULL) p->available=sqlite3_column_int64(s,3);
    p->persisted=sqlite3_column_int(s,4);
    sqlite3_snprintf(sizeof p->error,p->error,"%!.120s",rec_column(s,5));
    p->failed=sqlite3_column_int(s,6);
  }
  sqlite3_finalize(s);
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)
#endif
#endif
