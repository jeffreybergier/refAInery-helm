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

typedef struct {
  char id[65],scope[65];
  int version,changes;
} RFPodLoadRequest;
typedef struct {
  RFPodLoadRequest request;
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
  value.status=podcast_snapshot(db,value.request.scope,value.request.id,&value.slots,&value.count,&value.start);
  SDL_LockMutex(lock);
  if (l->state==POD_LOAD_READING && l->serial==serial) {
    l->value=value;
    l->state=POD_LOAD_READY;
  } else free(value.slots);
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)
#endif
