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
  for (int i=0; i<w->m_req_n; ++i) {
    RFImageJob *next=&w->m_req[i];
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
    if (!result && job->state==IMAGE_READING) w->m_req[i].state=IMAGE_SYNC;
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

static int cached_photo(RFStore *db, const RFImageJob *job, RFImageResult *out)
{
  RFAsset key={.part=-1};
  memcpy(key.room,job->thread,sizeof key.room);
  memcpy(key.event,job->event,sizeof key.event);
  out->photo_source=rf_asset_photo_acquire(db,&key);
  if (!out->photo_source) return 0;
  size_t length=0;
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
  for (;;) {
    RFImageJob job;
    SDL_LockMutex(w->lock);
    while (!SDL_AtomicGet(&w->stop) && !image_claim(w,1,&job))
      SDL_CondWait(w->photo_wake,w->lock);
    SDL_UnlockMutex(w->lock);
    if (SDL_AtomicGet(&w->stop)) break;
    RFImageResult out={.timing={.queued=job.queued,.started=SDL_GetTicks()}};
    /* No migrations or long busy waits here. LRU touches are best effort
     * when another writer owns the database. Retry opening on the next job. */
    if (!db.db && rf_store_connect(&db,w->profile.db)==SQLITE_OK)
      sqlite3_busy_timeout(db.db,0);
    int hit=db.db && cached_photo(&db,&job,&out);
    image_finish(w,&job,hit ? &out : NULL);
  }
  rf_store_close(&db);
  return 0;
}
