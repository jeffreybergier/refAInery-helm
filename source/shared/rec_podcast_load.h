#ifndef RF_REC_PODCAST_LOAD_H
#define RF_REC_PODCAST_LOAD_H
#include "media_session.h"

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
/* Same membership and order as the bounded list. Freeze only IDs and
 * bookmarks in a single SQLite read, never one full copy per episode. */
static RFMediaResult podcast_snapshot(RFStore *db,const char *scope,const char *id,
                                      RFPodcastSlot **slots,size_t *count,size_t *start)
{
  char sql[2048];
  int downloaded=!strcmp(scope,"downloaded");
  if (downloaded && !rec_podcast_has_files(db)) return RF_MEDIA_EMPTY;
  sqlite3_snprintf(sizeof sql,sql,"SELECT i.id," REC_POD_POSITION "%s%s WHERE (%s) ORDER BY %s",
    rec_podcast_keys(scope),downloaded ? "" : REC_POD_META,rec_podcast_filter(db,scope),rec_podcast_order(scope,0));
  sqlite3_stmt *s=rec_query(db,sql,scope);
  if (!s) return RF_MEDIA_IO;
  size_t n=0,cap=0,index=SIZE_MAX;
  RFPodcastSlot *list=NULL;
  RFMediaResult result=RF_MEDIA_IO;
  int rc;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    const char *item=rec_column(s,0);
    if (!rf_rec_id(item)) break;
    if (n==cap) {
      if (cap>SIZE_MAX/2/sizeof *list) { result=RF_MEDIA_NOMEM; break; }
      cap=cap ? 2*cap : 32;
      RFPodcastSlot *grown=realloc(list,cap*sizeof *list);
      if (!grown) { result=RF_MEDIA_NOMEM; break; }
      list=grown;
    }
    if (!strcmp(item,id)) index=n;
    strcpy(list[n].id,item);
    list[n++].bookmark_ms=sqlite3_column_int64(s,1);
  }
  sqlite3_finalize(s);
  if (rc!=SQLITE_DONE || index==SIZE_MAX) {
    free(list);
    return rc==SQLITE_DONE ? RF_MEDIA_EMPTY : result;
  }
  *slots=list; *count=n; *start=index;
  return RF_MEDIA_OK;
}

typedef struct { char id[65],scope[65]; } RFPodLoadRequest;
typedef struct {
  char cursor[RF_CURSOR_SIZE];
  sqlite3_int64 local;
} RFPodPlaylistVersion;

static int podcast_read_version(RFStore *db,const char *scope,RFPodPlaylistVersion *version)
{
  /* The published REC cursor covers the replicated catalog and bookmarks.
   * Local overlays affect only seen-filtered lists, and cache membership
   * affects only Downloaded. None depends on unrelated WAL commits. */
  *version=(RFPodPlaylistVersion){0};
  if (rf_store_cursor_get(db,RF_REC,version->cursor)!=SQLITE_OK) return 0;
  const char *query=NULL;
  if (!strcmp(scope,"up-next") || !strcmp(scope,"unplayed") || !strcmp(scope,"played"))
    query="SELECT version FROM rec_list_pending_version";
  else if (!strcmp(scope,"downloaded")) {
    query="SELECT version FROM podcast_ready_version";
    /* The media lane may not have opened device storage yet. */
    sqlite3_stmt *s=rec_query(db,"SELECT 1 FROM sqlite_master WHERE name='podcast_ready_version' AND type='table'","");
    int rc=s ? sqlite3_step(s) : SQLITE_ERROR;
    sqlite3_finalize(s);
    if (rc!=SQLITE_ROW) return rc==SQLITE_DONE;
  }
  if (!query) return 1;
  sqlite3_stmt *s=rec_query(db,query,"");
  int ok=s && sqlite3_step(s)==SQLITE_ROW;
  if (ok) version->local=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return ok;
}

typedef struct {
  RFPodLoadRequest request;
  RFPodPlaylistVersion version;
  RFPodcastSlot *slots;
  size_t count,start;
  RFMediaResult status;
} RFPodLoadResult;
typedef struct {
  enum { POD_LOAD_IDLE, POD_LOAD_REQUESTED, POD_LOAD_READING, POD_LOAD_READY } state;
  unsigned serial;
  RFPodLoadResult value;
} RFPodLoader;

/* Called locked. The worker owns its local snapshot; replacing a request or
 * leaving the notes pane cannot publish that snapshot afterward. */
static void pod_load_reset(RFPodLoader *l)
{
  free(l->value.slots);
  l->value=(RFPodLoadResult){0};
  l->state=POD_LOAD_IDLE;
  ++l->serial;
}

static void pod_load_read(RFPodLoader *l,RFStore *db,SDL_mutex *lock)
{
  RFPodLoadResult value=l->value;
  unsigned serial=l->serial;
  l->state=POD_LOAD_READING;
  SDL_UnlockMutex(lock);
  value.status=RF_MEDIA_IO;
  if (sqlite3_exec(db->db,"BEGIN",NULL,NULL,NULL)==SQLITE_OK) {
    /* Capture the token in the same snapshot as folder lookup and rows. */
    if (podcast_read_version(db,value.request.scope,&value.version))
      value.status=podcast_snapshot(db,value.request.scope,value.request.id,&value.slots,&value.count,&value.start);
    if (rf_store_commit(db)!=SQLITE_OK) {
      rf_store_rollback(db);
      value.status=RF_MEDIA_IO;
    }
  }
  SDL_LockMutex(lock);
  if (l->state==POD_LOAD_READING && l->serial==serial) {
    l->value=value;
    l->state=POD_LOAD_READY;
  } else free(value.slots);
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)
#endif
