#ifndef RF_REC_PODCAST_STORE_H
#define RF_REC_PODCAST_STORE_H
/* Included by rec_store.h. Read the committed projection and its outbox
 * overlays; the REC/media workers own all schema, files and transport. */
// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static const struct { const char *id,*title; RFRecRole role; } rec_podcast_menu[]={
  {"up-next","Up Next",REC_UP_NEXT}, {"in-progress","In Progress",REC_PROGRESS},
  {"unplayed","Unplayed",REC_UNREAD}, {"downloaded","Downloaded on this device",REC_DOWNLOADED},
  {"history","History",REC_HISTORY}, {"played","Played",REC_PLAYED}, {"all","All episodes",REC_ALL},
  {"settings","Podcast settings",REC_SETTINGS}
};

static inline const char *rec_podcast_title(const char *scope)
{
  for (size_t i=0;i<SDL_arraysize(rec_podcast_menu);++i)
    if (!strcmp(scope,rec_podcast_menu[i].id)) return rec_podcast_menu[i].title;
  return NULL;
}

static const char *rec_podcast_filter(const char *scope)
{
  if (!strcmp(scope,"up-next")) return "p.ordinal>0";
  if (!strcmp(scope,"in-progress")) return "p.position>0";
  if (!strcmp(scope,"unplayed")) return "h.active=1 AND i.seen=0";
  if (!strcmp(scope,"downloaded")) return "f.state='ready'";
  /* Keep removed shows accessible even if they were never listened to.
   * A read flag alone is not listening history: it belongs in Played. */
  if (!strcmp(scope,"history")) return "(h.active=0 OR p.listened>0 OR p.completed>0)";
  if (!strcmp(scope,"played")) return "i.seen=1";
  if (!strcmp(scope,"all")) return "h.active=1";
  /* Replication includes ancestors as placements; IN deduplicates a show. */
  return "h.active=1 AND (h.id=?1 OR h.id IN (SELECT source FROM rec_show_folders WHERE stage=0 AND id=?1))";
}

#define REC_POD_ITEMS " FROM rec_visible i JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.known=1 " \
  "LEFT JOIN rec_podcasts p ON p.stage=0 AND p.id=i.id "
#define REC_POD_FIELDS "coalesce(p.ref,''),p.artwork,p.duration,p.position,p.listened,p.ordinal,f.state,f.error," \
  "h.active=1 AND ((i.read=0 AND p.eligible=1) OR p.expires>(julianday('now')-2440587.5)*86400000)"

static const char *rec_podcast_files(RFStore *db)
{
  /* Until the worker opens device storage, notes and lists still work. */
  return rec_scalar(db,"SELECT EXISTS(SELECT 1 FROM sqlite_master WHERE type='table' AND name='podcast_files')","") ?
    " LEFT JOIN podcast_files f ON f.id=i.id AND f.ref=p.ref " :
    " LEFT JOIN (SELECT NULL AS state,NULL AS error) f ON 0 ";
}

static void rec_podcast_episode(sqlite3_stmt *s,int col,RFPodEpisode *p)
{
  const char *state=rec_column(s,col+6);
  *p=(RFPodEpisode){.duration=sqlite3_column_int64(s,col+2),.position=sqlite3_column_int64(s,col+3),
    .listened=sqlite3_column_int64(s,col+4),.ordinal=sqlite3_column_int64(s,col+5),
    .retained=sqlite3_column_int(s,col+8),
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
  char sql[1024];
  sqlite3_snprintf(sizeof sql,sql,"SELECT count(*)" REC_POD_ITEMS "%s WHERE %s",
    !strcmp(scope,"downloaded") ? rec_podcast_files(db) : "",rec_podcast_filter(scope));
  return rec_scalar(db,sql,scope);
}

/* One total order per scope. Only history ranks actual listening above
 * publication date. The queue's first ordinal sorts first. */
static const char *rec_podcast_order(const char *scope)
{
  if (!strcmp(scope,"up-next")) return "-coalesce(p.ordinal,0)";
  if (!strcmp(scope,"history")) return "max(coalesce(p.listened,0),coalesce(p.completed,0))";
  return "i.stamp";
}

static inline int rec_collection_position(RFStore *db,const char *scope,const char *id,int podcast)
{
  if (!podcast) return rec_position(db,scope,id);
  char sql[2048];
  const char *order=rec_podcast_order(scope);
  const char *files=!strcmp(scope,"downloaded") ? rec_podcast_files(db) : "", *filter=rec_podcast_filter(scope);
  sqlite3_snprintf(sizeof sql,sql,"WITH anchor AS (SELECT %s AS pos,i.stamp AS stamp" REC_POD_ITEMS
    "%s WHERE i.id=?2 AND (%s)) SELECT CASE WHEN EXISTS(SELECT 1 FROM anchor) THEN count(*) ELSE -1 END"
    REC_POD_ITEMS "%s CROSS JOIN anchor a WHERE (%s) AND "
    "(%s>a.pos OR (%s=a.pos AND (i.stamp>a.stamp OR (i.stamp=a.stamp AND i.id<?2))))",
    order,files,filter,files,filter,order,order);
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
    /* Aggregate the built-in counts together rather than scan the archive six times. */
    char sql[2048];
    sqlite3_snprintf(sizeof sql,sql,"SELECT sum(%s),sum(%s),sum(%s),sum(%s),sum(%s),0,sum(%s)"
      REC_POD_ITEMS "%s WHERE i.seen=0",rec_podcast_filter("up-next"),rec_podcast_filter("in-progress"),
      rec_podcast_filter("unplayed"),rec_podcast_filter("downloaded"),rec_podcast_filter("history"),
      rec_podcast_filter("all"),rec_podcast_files(db));
    sqlite3_stmt *s=rec_query(db,sql,"");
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
    "totals AS (SELECT i.source,count(*) n FROM rec_visible i JOIN rec_shows h "
      "ON h.stage=0 AND h.id=i.source AND h.active=1 WHERE i.seen=0 GROUP BY i.source),"
    "menu(id,title,role,unread,failed) AS ("
      "SELECT f.id,path,0,sum(n),0 FROM rec_show_folders f JOIN paths USING(id) LEFT JOIN totals USING(source) "
        "WHERE f.stage=0 GROUP BY f.id UNION ALL "
      "SELECT h.id,h.title,1,n,s.failed FROM rec_shows h LEFT JOIN totals ON source=h.id "
        "LEFT JOIN rec_sources s ON s.stage=0 AND s.id=h.id WHERE h.stage=0 AND h.active=1) "
    "SELECT *,role=1 AND (lag(role) OVER (ORDER BY role,title COLLATE NOCASE,id) IS NOT 1) "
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

static inline int rec_collection_fetch(RFStore *db,RFRecRow *rows,int limit,const char *scope,int first,RFRecSeek seek,int podcast)
{
  if (!podcast) return rec_fetch(db,rows,limit,scope,first,seek);
  if (!*scope) return rec_podcast_menu_fetch(db,rows,limit,first);
  const char *cmp=seek.direction>0 ? "<" : ">";
  char sql[2048],boundary[512]="";
  const char *order=rec_podcast_order(scope);
  if (seek.direction) sqlite3_snprintf(sizeof boundary,boundary,
    "AND (%s%s?4 OR (%s=?4 AND (i.stamp%s?5 OR (i.stamp=?5 AND i.id%s=?6))))",order,cmp,order,cmp,
    seek.direction>0 ? ">" : "<");
  sqlite3_snprintf(sizeof sql,sql,"SELECT i.id,i.title,h.title,i.seen,i.stamp,%s," REC_POD_FIELDS REC_POD_ITEMS
    "%s WHERE (%s) %s ORDER BY %s LIMIT ?2 OFFSET ?3",order,rec_podcast_files(db),rec_podcast_filter(scope),boundary,
    seek.direction<0 ? "6,i.stamp,i.id DESC" : "6 DESC,i.stamp DESC,i.id");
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
    r->tie=r->stamp;
    sqlite3_snprintf(sizeof r->id,r->id,"%s",rec_column(s,0));
    sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",rec_column(s,1));
    char age[32]; fmt_age(age,sizeof age,r->stamp/1000);
    sqlite3_snprintf(sizeof r->sub,r->sub,"%!.48s · %s",rec_column(s,2),age);
    rec_podcast_episode(s,6,&r->episode);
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
  /* Stable neighbors from the same SQLite snapshot as the ordinal and
   * version. Down means insert before the entry after the next one. */
  sqlite3_snprintf(sizeof sql,sql,"SELECT " REC_POD_FIELDS ","
    "(SELECT version FROM rec_pod_state WHERE stage=0),"
    "(SELECT id FROM rec_podcasts a WHERE a.stage=0 AND a.ordinal>0 AND a.ordinal<p.ordinal ORDER BY a.ordinal DESC LIMIT 1),"
    "(SELECT id FROM rec_podcasts a WHERE a.stage=0 AND a.ordinal>p.ordinal AND p.ordinal>0 ORDER BY a.ordinal LIMIT 1),"
    "(SELECT id FROM rec_podcasts a WHERE a.stage=0 AND a.ordinal>p.ordinal AND p.ordinal>0 ORDER BY a.ordinal LIMIT 1 OFFSET 1)"
    REC_POD_ITEMS "%s WHERE i.id=?1",rec_podcast_files(db));
  sqlite3_stmt *s=rec_query(db,sql,id);
  v->episode=(RFPodEpisode){0}; v->queue_version=-1;
  v->previous[0]=v->next[0]=v->after_next[0]=v->file_error[0]=0;
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    rec_podcast_episode(s,0,&v->episode);
    if (sqlite3_column_type(s,9)!=SQLITE_NULL) v->queue_version=sqlite3_column_int64(s,9);
    sqlite3_snprintf(sizeof v->file_error,v->file_error,"%!.120s",rec_column(s,7));
    sqlite3_snprintf(sizeof v->previous,v->previous,"%s",rec_column(s,10));
    sqlite3_snprintf(sizeof v->next,v->next,"%s",rec_column(s,11));
    sqlite3_snprintf(sizeof v->after_next,v->after_next,"%s",rec_column(s,12));
  }
  sqlite3_finalize(s);
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
static void rec_podcast_settings(RFStore *db,RFPodSettings *p)
{
  *p=(RFPodSettings){.wifi=-1,.available=-1};
  sqlite3_stmt *s=rec_query(db,"SELECT allow_other,wifi,usage,available,persisted,error FROM podcast_settings WHERE singleton=1","");
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    p->ready=1;
    p->allow_other=sqlite3_column_int(s,0); p->wifi=sqlite3_column_int(s,1);
    p->usage=sqlite3_column_int64(s,2);
    if (sqlite3_column_type(s,3)!=SQLITE_NULL) p->available=sqlite3_column_int64(s,3);
    p->persisted=sqlite3_column_int(s,4);
    sqlite3_snprintf(sizeof p->error,p->error,"%!.120s",rec_column(s,5));
  }
  sqlite3_finalize(s);
  p->failed=rec_scalar(db,"SELECT count(*) FROM podcast_files WHERE state='failed'","");
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)
#endif
#endif
