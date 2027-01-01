/* Included by noc_worker.c. Each producer owns at most one active request.
 * Keep it in the shared queue through completion so redraws cannot requeue
 * a decode in progress. Never retain a pointer across an unlock: a tap can
 * move the active request when prioritizing the viewer. */
static int image_sync_pending(const RFNocWorker *w)
{
  for (int i=0;i<w->m_req_n;++i)
    if (w->m_req[i].state==IMAGE_SYNC) return 1;
  return 0;
}

static int image_claim(RFNocWorker *w, int local, RFImageJob *job)
{
  /* Reserve one ready slot for sync even if it is waiting on HTTP. Never
   * build up a queue of full-resolution viewer buffers. */
  int cached=0, full=0;
  for (int i=0;i<w->m_ready_n;++i) {
    cached+=w->m_ready[i].timing.cached;
    full|=w->m_ready[i].part==RF_PHOTO_FULL;
  }
  if (local ? cached >= (int)SDL_arraysize(w->m_ready)-1 : w->m_ready_n>cached) return 0;
  for (int speculative=0;speculative<=local;++speculative) for (int i=0; i<w->m_req_n; ++i) {
    RFImageJob *next=&w->m_req[i];
    if (next->speculative!=speculative) continue;
    if (next->state != (local ? IMAGE_LOCAL : IMAGE_SYNC)) continue;
    if (full && next->part==RF_PHOTO_FULL) return 0;
    next->state=local ? IMAGE_READING : IMAGE_FETCHING;
    *job=*next;
    return 1;
  }
  return 0;
}

static void image_remove(RFNocWorker *w, int i)
{
  --w->m_req_n;
  memmove(w->m_req+i,w->m_req+i+1,(size_t)(w->m_req_n-i)*sizeof *w->m_req);
}

/* A miss changes ownership in place. The existing sync path rechecks the
 * cache, grant and retry policy, including a download that raced this read. */
static void image_finish(RFNocWorker *w, const RFImageJob *job, RFImageResult *result)
{
  SDL_LockMutex(w->lock);
  for (int i=0;i<w->m_req_n;++i) {
    if (w->m_req[i].state!=job->state) continue;
    /* The UI may have promoted the in-flight request during the read. */
    if (!result && job->state==IMAGE_READING && !w->m_req[i].speculative) w->m_req[i].state=IMAGE_SYNC;
    else image_remove(w,i);
    break;
  }
  if (result) {
    memcpy(result->thread,job->thread,sizeof result->thread);
    memcpy(result->event,job->event,sizeof result->event);
    result->part=job->part;
    result->timing.cached=job->state==IMAGE_READING;
    w->m_ready[w->m_ready_n++]=*result;
  }
  SDL_UnlockMutex(w->lock);
  if (result) wake_ui(w);
}

/* The foreground bubble and background downloads already have validated
 * RGBA. Only the full viewer needs to keep its pixels at display size. */
static int save_photo_preview(RFStore *db, const RFAsset *key, const RFResponse *response,
                              int64_t now, int64_t limit, int64_t source,
                              unsigned char *rgba, int *width, int *height)
{
  if (key->kind!=RF_ORIGINAL && key->kind!=RF_RECENT_PHOTO)
    return rf_asset_photo_save(db,key,response->data,response->length,now,limit,source);
  int large=*width>RF_CHAT_EDGE || *height>RF_CHAT_EDGE;
  size_t length=0;
  rf_chat_thumbnail(rgba,width,height);
  unsigned char *preview=large ? rf_thumbnail_encode(rgba,*width,*height,&length) : NULL;
  int ok=rf_asset_photo_prepared(db,key,response->data,response->length,now,limit,source,
                                large ? preview : rgba,length);
  free(preview);
  return ok;
}

/* No HTTP and no LRU touch. Do not hold a reader or writer while decoding.
 * A no-op marker skips small originals and invalid legacy data on later runs. */
static int thumbnail_backfill(RFStore *db)
{
  int64_t ticket=0;
  size_t size=0,length=0;
  char *data=rf_thumbnail_next(db,&ticket,&size);
  if (!data) return 0;
  int w=0,h=0;
  unsigned char *rgba=NULL,*preview=NULL;
  if ((size<3 || memcmp(data,"GIF",3)) &&
      rf_media_decode((const unsigned char *)data,size,RF_DECODE_BYTES/4,&rgba,&w,&h) &&
      (w>RF_CHAT_EDGE || h>RF_CHAT_EDGE)) {
    rf_chat_thumbnail(rgba,&w,&h);
    preview=rf_thumbnail_encode(rgba,w,h,&length);
  }
  free(rgba);
  free(data);
  int ok=rf_thumbnail_finish(db,ticket,preview,length,RF_ORIGINAL_BYTES);
  free(preview);
  return ok;
}

static int podcast_allowed(RFStore *db,const char *thread,const char *event)
{
  sqlite3_stmt *s=NULL;
  int allowed=sqlite3_prepare_v2(db->db,"SELECT 1 FROM rec_podcasts WHERE stage=0 AND id=?1 AND artwork=?2",
    -1,&s,NULL)==SQLITE_OK && sqlite3_bind_text(s,1,thread,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(s,2,event+7,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW;
  sqlite3_finalize(s);
  return allowed;
}

static int cached_podcast(RFStore *db,const RFImageJob *job,RFImageResult *out)
{
  RFAsset key={.part=-1};
  memcpy(key.room,job->thread,sizeof key.room);
  memcpy(key.event,job->event,sizeof key.event);
  size_t size=0;
  if (!podcast_allowed(db,key.room,key.event)) return 0;
  char *data=rf_asset_read(db,&key,time(NULL),&size);
  if (!data) return 0;
  out->timing.read=SDL_GetTicks();
  int ok=(size<3 || memcmp(data,"GIF",3)) && rf_podcast_decode((unsigned char *)data,size,
    RF_DECODE_BYTES/4,&out->rgba,&out->w,&out->h);
  free(data);
  out->timing.ready=out->timing.decoded=SDL_GetTicks();
  return ok;
}

static int cached_photo(RFStore *db, const RFImageJob *job, RFImageResult *out)
{
  RFAsset key={.part=-1};
  memcpy(key.room,job->thread,sizeof key.room);
  memcpy(key.event,job->event,sizeof key.event);
  out->photo_source=rf_asset_photo_acquire(db,&key);
  if (!out->photo_source) return 0;
  size_t length=0;
  if (job->part!=RF_PHOTO_FULL) {
    int64_t ticket=0;
    char *preview=rf_thumbnail_read(db,&key,out->photo_source,time(NULL),&length,&ticket);
    if (preview) {
      out->timing.read=SDL_GetTicks();
      int ok=(length<3 || memcmp(preview,"GIF",3)) &&
        rf_media_decode((const unsigned char *)preview,length,RF_CHAT_EDGE*RF_CHAT_EDGE,
                        &out->rgba,&out->w,&out->h);
      free(preview);
      if (ok && out->w<=RF_CHAT_EDGE && out->h<=RF_CHAT_EDGE) {
        out->timing.thumbnail=1;
        out->timing.ready=out->timing.decoded=SDL_GetTicks();
        return 1;
      }
      free(out->rgba);
      out->rgba=NULL;
      rf_thumbnail_repair(db,ticket);
    }
  }
  char *data=rf_asset_read(db,&key,time(NULL),&length);
  if (!data) return 0;
  /* Legacy GIFs use stb's shared GIF error string on non-TLS builds, even
   * with failure strings disabled. Leave those to the original worker. */
  if (length>=3 && !memcmp(data,"GIF",3)) {
    free(data);
    return 0;
  }
  out->timing.read=SDL_GetTicks();
  int ok=rf_media_decode((const unsigned char *)data,length,RF_DECODE_BYTES/4,
                         &out->rgba,&out->w,&out->h);
  free(data);
  if (!ok) return 0;
  out->timing.decoded=SDL_GetTicks();
  if (job->part!=RF_PHOTO_FULL && (out->w>RF_CHAT_EDGE || out->h>RF_CHAT_EDGE)) {
    rf_chat_thumbnail(out->rgba,&out->w,&out->h);
    /* In-place downsampling otherwise retains up to 4 MiB per tiny preview. */
    unsigned char *small=realloc(out->rgba,(size_t)out->w*out->h*4);
    if (small) out->rgba=small;
  }
  out->timing.ready=SDL_GetTicks();
  return 1;
}

static int photo_work(void *opaque)
{
  RFNocWorker *w=opaque;
  RFStore db={0};
  Uint32 idle=500;
  for (;;) {
    RFImageJob job;
    int maintenance=0;
    SDL_LockMutex(w->lock);
    while (!SDL_AtomicGet(&w->stop) && !image_claim(w,1,&job)) {
      int rc=SDL_CondWaitTimeout(w->photo_wake,w->lock,idle);
      if (rc==SDL_MUTEX_TIMEDOUT && !w->m_ready_n && !w->m_req_n) {
        maintenance=1;
        break;
      }
    }
    SDL_UnlockMutex(w->lock);
    if (SDL_AtomicGet(&w->stop)) break;
    Uint32 started=SDL_GetTicks();
    /* No migrations or long busy waits here. LRU touches are best effort
     * when another writer owns the database. Retry opening on the next job. */
    if (!db.db && rf_store_connect(&db,w->profile.db)==SQLITE_OK)
      sqlite3_busy_timeout(db.db,0);
    if (maintenance) {
      idle=db.db && thumbnail_backfill(&db) ? 250 : 10000;
      continue;
    }
    idle=500;
    RFImageResult out={.timing={.queued=job.queued,.started=started}};
    int hit=db.db && (job.part==RF_POD_PREVIEW ? cached_podcast(&db,&job,&out) : cached_photo(&db,&job,&out));
    image_finish(w,&job,hit ? &out : NULL);
  }
  rf_store_close(&db);
  return 0;
}
