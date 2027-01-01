#define SDL_MAIN_HANDLED
/* The stalled-sync scenario uses real threads with a gated fake transport.
 * Other scenarios publish revisions directly without starting a worker. */
#include "../../native/noc_worker.c"
#define main helm_main
#include "../../shared/main.c"
#undef main

#include <assert.h>
#include <unistd.h>

static SDL_sem *blocked, *resume_sync;

static const char room[]="!photo:fixture.test", event[]="$photo";
static const char image[]="P6\n1 1\n255\n\326\135\071";
static const char replacement[]="P6\n1 1\n255\n\103\171\337";
enum { OLD_PIXEL=0xd65d39, NEW_PIXEL=0x4379df };

static int downloads,oversized;
static RFNocWorker *interrupt_after_one;

int __wrap_rf_noc_request(const RFNoc *noc,const char *path,const char *body,RFResponse *response)
{
  if (blocked) {
    static int started;
    if (!started) {
      started=1;
      SDL_SemPost(blocked);
      assert(!SDL_SemWaitTimeout(resume_sync,5000));
    }
    if (strncmp(path,"/api/mess/media?",16) || strstr(path,"&part=")) return 0;
    assert(strstr(path,"missing") && strstr(path,"rendition=helm-v1"));
    *response=(RFResponse){200,strdup(replacement),sizeof replacement-1};
    return 1;
  }
  if (!strcmp(noc->origin,"burst-fixture")) {
    assert(!strncmp(path,"/api/mess/media?",16) && !body);
    ++downloads;
    if (interrupt_after_one) interrupt_after_one->m_req_n=1;
    response->status=200;
    assert(strstr(path,"&rendition=helm-v1"));
    response->data=strdup(oversized ? "P6\n4000 3000\n255\nabc" : image);
    response->length=strlen(response->data);
    return 1;
  }
  assert(!strcmp(noc->origin,"photo-denied-fixture") && !body);
  assert(!strncmp(path,"/api/mess/history?",sizeof "/api/mess/history?"-1));
  *response=(RFResponse){.status=403};
  return 1;
}

static void download_burst(RFNocWorker *w,RFStore *db)
{
  RFNoc noc={.origin="burst-fixture"};
  for (int i=0;i<12;++i) assert(rf_asset_schedule(db,room,event,i,RF_VISUAL));
  interrupt_after_one=w;
  assert(enrich_burst(w,&noc,db,0,"") && downloads==1);
  assert(enrich_burst(w,&noc,db,0,"") && downloads==1);
  interrupt_after_one=NULL;
  w->m_req_n=0;
  assert(enrich_burst(w,&noc,db,0,"") && downloads>2 && downloads<12);
  SDL_AtomicSet(&w->bunk_revoked,BUNK_HIDDEN);
  w->sync.bunk_disabled=1; /* A profile without BUNK can still download chat media. */
  assert(!enrich_burst(w,&noc,db,0,"") && downloads==12);
  assert(rf_asset_schedule(db,room,event,12,RF_VISUAL));
  oversized=1;
  int64_t now=time(NULL);
  assert(enrich(w,&noc,db,now));
  RFChatAssetCounts counts;
  assert(rf_chat_counts(db,now,&counts) && counts.received.cached==12 && counts.received.deferred==1);
  oversized=0;
  assert(enrich(w,&noc,db,now+300));
  assert(rf_chat_counts(db,now+300,&counts) && counts.received.cached==13 && !counts.received.deferred);
  /* A legacy recent photo is validated locally before requesting a replacement. */
  assert(rf_store_entry(db,RF_MESS,room,event,now,"Fixture","")==SQLITE_OK);
  assert(rf_store_entry_meta(db,RF_MESS,room,event,0,0,"","image","fixture",1,"","")==SQLITE_OK);
  assert(rf_asset_schedule_photo(db,room,event,now,now));
  RFAsset legacy;
  assert(rf_asset_next(db,now,&legacy));
  int64_t source=rf_asset_photo_acquire(db,&legacy);
  assert(rf_asset_photo_save(db,&legacy,image,sizeof image-1,now,10,source));
  assert(rf_asset_defer(db,&legacy,0) && enrich(w,&noc,db,now) && downloads==14);
  assert(rf_asset_photo_save(db,&legacy,"bad",3,now,10,source));
  assert(rf_asset_defer(db,&legacy,0) && enrich(w,&noc,db,now) && downloads==15);
  assert(rf_chat_counts(db,now,&counts) && counts.photos.cached==1 && !counts.photos.pending);
  SDL_AtomicSet(&w->bunk_revoked,0);
  w->sync.bunk_disabled=0;
  assert(sqlite3_exec(db->db,"DELETE FROM noc_assets",NULL,NULL,NULL)==SQLITE_OK);
}

static void tap(App *a, SDL_Rect b)
{
  int x=b.x+b.w/2,y=b.y+b.h/2;
  route_pointer(a,0,x,y,0);
  route_pointer(a,2,x,y,0);
}

static void tap_control(App *a,int id)
{
  SDL_Rect box;
  assert(box_for(a,id,&box));
  tap(a,box);
}

static void settle_route(App *a)
{
  advance_effects(a,a->enter_started+1000);
  assert(!a->slide && advance(a,0)==1);
  draw(a);
}

static Uint32 pixel(App *a,int x,int y)
{
  SDL_Rect one={x,y,1,1};
  Uint32 rgb;
  assert(!SDL_RenderReadPixels(a->renderer,&one,SDL_PIXELFORMAT_ARGB8888,&rgb,sizeof rgb));
  return rgb & 0xffffff;
}

static void image_metadata(App *a, int redacted, int available)
{
  assert(rf_store_entry_meta(&a->store,RF_MESS,room,event,0,redacted,"","image","fixture",
                             available,"","")==SQLITE_OK);
}

/* A decode already in the ready slot can outlive the source that produced
 * it. Deliver pixel buffers at that boundary, never simulate an HTTP fetch. */
static void ready_photo(App *a, int64_t source, const char *bytes, size_t size)
{
  RFNocWorker *w=a->noc;
  assert(!w->m_ready_n);
  strcpy(w->m_ready[0].thread,room);
  strcpy(w->m_ready[0].event,event);
  w->m_ready[0].part=-1;
  w->m_ready[0].photo_source=source;
  w->m_ready[0].rgba=NULL;
  if (bytes) assert(rf_media_decode((const unsigned char *)bytes,size,4,&w->m_ready[0].rgba,
                                  &w->m_ready[0].w,&w->m_ready[0].h));
  w->m_ready_n=1;
}

/* Two 1024x768 results used to evict one another continuously. Exercise
 * the real worker sizing, UI upload, repeated prefetch and viewer paths. */
static void adjacent_photos(App *a)
{
  RFNocWorker *w=a->noc;
  a->leaf=LIST;
  Pane *p=a->pane=&a->panes[LIST];
  strcpy(p->thread,room);
  strcpy(p->photo,event);
  p->count=p->win_n=2;
  char keys[2][MEDIA_KEY_SIZE];
  int64_t sources[2];
  for (int i=0;i<2;i++) {
    RFEntry *e=&p->win_entries[i];
    strcpy(e->id,i ? "$second" : event);
    strcpy(e->media_kind,"image");
    e->media_available=1;
    assert(rf_store_entry(&a->store,RF_MESS,room,e->id,1,"Observer","[Image]")==SQLITE_OK);
    assert(rf_store_entry_meta(&a->store,RF_MESS,room,e->id,0,0,"","image","",1,"","")==SQLITE_OK);
    RFAsset asset={.part=-1};
    strcpy(asset.room,room);
    strcpy(asset.event,e->id);
    sources[i]=rf_asset_photo_acquire(&a->store,&asset);
    assert(sources[i] && !rf_media_key_of(keys[i],sizeof keys[i],room,e->id,-1));
  }
  for (int i=0;i<3;i++) {
    int index=i%2, part=i<2 ? -1 : RF_PHOTO_FULL;
    ready_photo(a,sources[index],NULL,0);
    strcpy(w->m_ready[0].event,p->win_entries[index].id);
    w->m_ready[0].part=part;
    int width=1024,height=768;
    unsigned char *pixels=malloc((size_t)width*height*4);
    assert(pixels);
    memset(pixels,255,(size_t)width*height*4);
    if (part==-1) rf_chat_thumbnail(pixels,&width,&height);
    w->m_ready[0].rgba=pixels;
    w->m_ready[0].w=width;
    w->m_ready[0].h=height;
    reap_media(a);
    if (!i) continue;
    for (int frame=0;frame<10;frame++) {
      prefetch_entries(a,(RFRange){0,2});
      assert(!w->m_req_n && media_cache_find(a,keys[0])>=0 && media_cache_find(a,keys[1])>=0);
    }
  }
  char full[MEDIA_KEY_SIZE];
  assert(!rf_media_key_of(full,sizeof full,room,event,RF_PHOTO_FULL));
  int slot=media_cache_find(a,full);
  assert(slot>=0 && a->media_w[slot]==1024 && a->media_h[slot]==768);
  assert(a->media_photo_source[slot]==sources[0]);
  /* A result for the previously open viewer must not replace this one. */
  ready_photo(a,sources[1],image,sizeof image-1);
  strcpy(w->m_ready[0].event,"$second");
  w->m_ready[0].part=RF_PHOTO_FULL;
  reap_media(a);
  assert(media_cache_find(a,full)==slot);
  for (int i=0;i<(int)SDL_arraysize(w->m_req);i++)
    assert(rf_noc_worker_media_request(w,room,event,i));
  assert(rf_noc_worker_media_request(w,room,event,RF_PHOTO_FULL));
  assert(w->m_req[0].part==RF_PHOTO_FULL && w->m_req_n==(int)SDL_arraysize(w->m_req));
  release_textures(a);
  assert(media_cache_find(a,full)<0 && media_cache_find(a,keys[0])<0);
}

static int idle_decoder(void *arg) { (void)arg; return 0; }

/* Step the decoder by hand to exercise a viewport reversal and promotion
 * during a disk miss without depending on thread scheduling. */
static void podcast_priority(App *app)
{
  RFNocWorker *w=app->noc;
  w->photo_wake=SDL_CreateCond();
  w->photo_thread=SDL_CreateThread(idle_decoder,"Idle decoder",NULL);
  assert(w->photo_wake && w->photo_thread);
  RFRecView *v=&app->pane->rec;
  v->n=40;
  for (int i=0;i<v->n;++i) {
    snprintf(v->rows[i].id,sizeof v->rows[i].id,"%064x",i+1);
    snprintf(v->rows[i].episode.artwork,sizeof v->rows[i].episode.artwork,"%064x",100+i);
  }
  podcast_window(app,v,(RFRange){12,20});
  assert(w->m_req_n==20 && w->m_req[8].speculative && !strcmp(w->m_req[8].thread,v->rows[20].id));
  RFImageJob job;
  for (int i=0;i<8;++i) {
    assert(image_claim(w,1,&job) && !job.speculative);
    image_remove(w,0);
  }
  assert(image_claim(w,1,&job) && job.speculative);
  assert(rf_noc_worker_media_request(w,job.thread,job.event,RF_POD_PREVIEW));
  image_finish(w,&job,NULL);
  assert(image_claim(w,0,&job) && !job.speculative && !strcmp(job.thread,v->rows[20].id));
  image_finish(w,&job,NULL);
  podcast_window(app,v,(RFRange){11,19});
  assert(w->m_req_n==20 && v->cover_reverse);
  assert(!strcmp(w->m_req[8].thread,v->rows[10].id));
  assert(image_claim(w,1,&job) && !job.speculative);
  rf_noc_worker_podcast_reset(w);
  assert(w->m_req_n==8 && w->m_req[0].state==IMAGE_READING);
  w->m_req_n=0;
  SDL_WaitThread(w->photo_thread,NULL); w->photo_thread=NULL;
  SDL_DestroyCond(w->photo_wake); w->photo_wake=NULL;
}

static void stalled_sync(RFNocWorker *w)
{
  char file[]="/tmp/helm-photo-XXXXXX";
  int fd=mkstemp(file);
  assert(fd>=0);
  close(fd);
  RFStore db={0};
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  assert(rf_store_thread(&db,RF_MESS,room,1,"Fixture")==SQLITE_OK);
  RFAsset key={.part=-1,.kind=RF_ORIGINAL};
  strcpy(key.room,room);
  strcpy(key.event,event);
  assert(rf_store_entry(&db,RF_MESS,room,event,1,"Fixture","")==SQLITE_OK);
  assert(rf_store_entry_meta(&db,RF_MESS,room,event,0,0,"","image","",1,"","")==SQLITE_OK);
  int64_t source=rf_asset_photo_acquire(&db,&key);
  assert(source && rf_asset_photo_save(&db,&key,image,sizeof image-1,1,RF_ORIGINAL_BYTES,source));
  RFAsset cover={.part=-1,.kind=RF_VISUAL};
  snprintf(cover.room,sizeof cover.room,"%064x",1);
  snprintf(cover.event,sizeof cover.event,"podart:%064x",2);
  assert(!sqlite3_exec(db.db,"INSERT INTO rec_podcasts(stage,id,artwork) VALUES(0,printf('%064x',1),printf('%064x',2))",NULL,NULL,NULL));
  assert(rf_asset_save(&db,&cover,image,sizeof image-1,1,RF_VISUAL_BYTES));
  assert(rf_image_prepare(&db,&cover));
  RFAsset stale=cover;
  snprintf(stale.event,sizeof stale.event,"podart:%064x",3);
  assert(rf_asset_save(&db,&stale,image,sizeof image-1,1,RF_VISUAL_BYTES));
  strcpy(w->profile.db,file);
  strcpy(w->profile.origin,"https://fixture.invalid");
  blocked=SDL_CreateSemaphore(0);
  resume_sync=SDL_CreateSemaphore(0);
  w->startup_wake=SDL_CreateSemaphore(0);
  assert(blocked && resume_sync && w->startup_wake && rf_noc_worker_start(w));
  assert(!SDL_SemWaitTimeout(blocked,3000));
  /* A real cache miss ahead of two hits must not serialize them on HTTP. */
  assert(rf_store_entry(&db,RF_MESS,room,"$missing",1,"Fixture","")==SQLITE_OK);
  assert(rf_store_entry_meta(&db,RF_MESS,room,"$missing",0,0,"","image","",1,"","")==SQLITE_OK);
  /* WAL readers must not queue behind a writer just to touch the LRU. */
  assert(sqlite3_exec(db.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_noc_worker_media_request(w,room,"$missing",-1));
  for (int i=0;i<10;++i) assert(rf_noc_worker_media_request(w,room,event,-1));
  assert(rf_noc_worker_media_request(w,room,event,RF_PHOTO_FULL));
  int ready=0;
  for (int i=0;i<200 && ready<2;++i) {
    SDL_Delay(5);
    SDL_LockMutex(w->lock);
    ready=w->m_ready_n;
    SDL_UnlockMutex(w->lock);
  }
  assert(ready==2); /* Both decodes finished before the first UI upload. */
  int seen=0;
  for (int i=0;i<2;++i) {
    int part,width,height;
    unsigned char *rgba=NULL;
    int64_t grant=0;
    RFPhotoTiming timing={0};
    assert(rf_noc_worker_media_take(w,NULL,NULL,&part,&rgba,&width,&height,&grant,&timing));
    assert(timing.cached && timing.ready-timing.queued<2000);
    assert(grant==source && width==1 && height==1 && rgba && rgba[0]==0xd6);
    seen|=part==-1 ? 1 : part==RF_PHOTO_FULL ? 2 : 0;
    free(rgba);
  }
  assert(seen==3);
  /* Cached covers must not wait for sync, or be mistaken for chat grants. */
  assert(rf_noc_worker_media_request(w,cover.room,cover.event,RF_POD_PREVIEW));
  unsigned char *pixels=NULL;
  int received=0;
  for (int i=0;i<200;++i) {
    if (rf_noc_worker_media_take(w,NULL,NULL,&received,&pixels,NULL,NULL,NULL,NULL)) break;
    SDL_Delay(5);
  }
  assert(received==RF_POD_PREVIEW && pixels && pixels[0]==0xd6);
  free(pixels);
  /* A player also reads its retained original without waiting for HTTP. */
  assert(rf_noc_worker_media_request(w,cover.room,cover.event,-1));
  pixels=NULL;
  for (int i=0;i<200;++i) {
    if (rf_noc_worker_media_take(w,NULL,NULL,&received,&pixels,NULL,NULL,NULL,NULL)) break;
    SDL_Delay(5);
  }
  assert(received==-1 && pixels && pixels[0]==0xd6);
  free(pixels);
  /* A revoked cached key cannot surface or fall back to HTTP. Queue a
   * valid disk-only read behind it as a barrier on the same decoder. */
  assert(rf_noc_worker_podcast_ahead(w,stale.room,stale.event));
  assert(rf_noc_worker_podcast_ahead(w,cover.room,cover.event));
  char returned[512]={0};
  pixels=NULL;
  for (int i=0;i<200;++i) {
    if (rf_noc_worker_media_take(w,NULL,returned,&received,&pixels,NULL,NULL,NULL,NULL)) break;
    SDL_Delay(5);
  }
  assert(pixels && !strcmp(returned,cover.event));
  free(pixels);
  SDL_LockMutex(w->lock);
  for (int i=0;i<w->m_req_n;++i) assert(w->m_req[i].part!=RF_POD_PREVIEW);
  SDL_UnlockMutex(w->lock);
  /* Even a queue filled by speculative artwork cannot block a disk hit. */
  for (int i=0;i<(int)SDL_arraysize(w->m_req)-1;++i)
    assert(rf_noc_worker_media_request(w,room,event,i));
  assert(rf_noc_worker_media_request(w,room,event,-1));
  unsigned char *preview=NULL;
  for (int i=0;i<200;++i) {
    if (rf_noc_worker_media_take(w,NULL,NULL,NULL,&preview,NULL,NULL,NULL,NULL)) break;
    SDL_Delay(5);
  }
  assert(preview && preview[0]==0xd6);
  free(preview);
  assert(rf_store_rollback(&db)==SQLITE_OK);
  SDL_SemPost(resume_sync);
  /* Only the miss takes the transport path. Reopening it is a local hit. */
  for (int cached=0;cached<=1;++cached) {
    if (cached) assert(rf_noc_worker_media_request(w,room,"$missing",-1));
    unsigned char *rgba=NULL;
    int64_t grant=0;
    RFPhotoTiming timing={0};
    for (int i=0;i<400;++i) {
      if (rf_noc_worker_media_take(w,NULL,NULL,NULL,&rgba,NULL,NULL,&grant,&timing)) break;
      SDL_Delay(5);
    }
    assert(rgba && rgba[0]==0x43 && grant && grant!=source && timing.cached==cached);
    free(rgba);
  }
  rf_noc_worker_close(w);
  SDL_DestroySemaphore(blocked);
  SDL_DestroySemaphore(resume_sync);
  rf_store_close(&db);
  unlink(file);
}

static int count_sql(unsigned type,void *ctx,void *stmt,void *sql)
{
  (void)type; (void)stmt; (void)sql;
  ++*(unsigned *)ctx;
  return 0;
}

static void open_photo(App *a)
{
  int y=list_top(a)+rf_list_y(&a->pane->lv,0,row_height(a))-(int)a->pane->lv.pos;
  tap(a,(SDL_Rect){60,y+36,4,4});
  assert(pane_layer(a->pane)==PRESENT_PHOTO && advance(a,0)==1);
}

int main(int argc,char **argv)
{
  const char *scenario=argc>1 ? argv[1] : "open";
  int dismiss=!strcmp(scenario,"dismiss"), foreground=!strcmp(scenario,"foreground");
  int opening=!strcmp(scenario,"opening"), coalesced=!strcmp(scenario,"coalesced");
  int released=!strcmp(scenario,"released"), evicted=!strcmp(scenario,"evicted");
  int backfill_pending=!strcmp(scenario,"backfill-pending");
  int loading=!strcmp(scenario,"loading") || backfill_pending, closed=!strcmp(scenario,"closed");
  int held=!strcmp(scenario,"held-done"), backfill_denied=!strcmp(scenario,"backfill-denied") || backfill_pending;
  assert(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER));
  SDL_Window *window=SDL_CreateWindow("Photo refresh fixture",0,0,320,548,SDL_WINDOW_HIDDEN);
  assert(window);
  App *a=calloc(1,sizeof *a);
  assert(a);
  a->window=window;
  a->renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
  assert(a->renderer);
  a->pane=&a->panes[HOME];
  a->networked=a->animate_feedback=1;
  a->noc=calloc(1,sizeof *a->noc);
  assert(a->noc && (a->noc->lock=SDL_CreateMutex()));
  a->noc->wake_event=SDL_RegisterEvents(1);
  assert(a->noc->wake_event!=(Uint32)-1);
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK && rf_noc_outbox_init(&a->store));
  if (!strcmp(scenario,"stalled-sync")) {
    podcast_priority(a);
    stalled_sync(a->noc);
    a->noc=NULL;
    goto finish;
  }
  if (!strcmp(scenario,"open")) download_burst(a->noc,&a->store);
  assert(rf_store_thread(&a->store,RF_MESS,room,1,"Synthetic photos")==SQLITE_OK);
  if (!strcmp(scenario,"adjacent")) {
    adjacent_photos(a);
    goto finish;
  }
  assert(rf_store_entry(&a->store,RF_MESS,room,event,1,"Observer","[Image]")==SQLITE_OK);
  image_metadata(a,0,1);
  RFAsset asset={.part=-1,.kind=RF_ORIGINAL};
  strcpy(asset.room,room);
  strcpy(asset.event,event);
  int64_t source=0;
  if (backfill_pending) {
    /* The user opens a photo before the worker starts its queued decode. */
    assert(rf_asset_schedule(&a->store,room,event,-1,RF_VISUAL));
  } else {
    source=rf_asset_photo_acquire(&a->store,&asset);
    assert(source>0 && rf_asset_photo_save(&a->store,&asset,image,sizeof image-1,1,RF_ORIGINAL_BYTES,source));
  }
  char key[MEDIA_KEY_SIZE];
  assert(!rf_media_key_of(key,sizeof key,room,event,-1));
  if (!loading) ready_photo(a,source,image,sizeof image-1);
  apply_theme(a,&rf_after_hours);
  layout(a,window);
  draw(a);
  tap_control(a,ELEM_MESS);
  settle_route(a);
  tap_control(a,ELEM_ROWS);
  settle_route(a);
  tap_control(a,ELEM_ROWS);
  settle_route(a);
  assert(a->pane->screen==DETAIL && !strcmp(a->pane->thread,room));
  int slot=media_cache_find(a,key);
  assert((slot<0)==loading);
  assert(!!a->ui.icons[RF_ICON_HOURGLASS]==loading);
  open_photo(a);
  RFPresentation *layer=&a->pane->presentation;
  advance_effects(a,layer->start+RF_PRESENT_MS/(opening ? 2 : 1));
  draw(a);
  assert((pixel(a,160,275+layer->offset)==OLD_PIXEL)!=loading);
  if (loading) {
    /* The pending photo has no pixels yet. The hourglass is centered in
     * the viewer's content area, below the navigation bar. */
    int cy=NAV_BAR_H+(a->height-NAV_BAR_H-6)/2;
    assert(pixel(a,a->width/2,cy)!=pixel(a,12,cy));
  }
  if (opening) assert(layer->moving && layer->offset);
  if (!opening && !loading) {
    SDL_Texture *texture=a->media_tex[slot];
    /* Ordinary disk LRU trims the bytes, not the authorized generation. */
    RFAsset other=asset;
    strcpy(other.event,"$other");
    assert(rf_asset_save(&a->store,&other,image,sizeof image-1,2,sizeof image-1));
    size_t size;
    assert(!rf_asset_read(&a->store,&asset,3,&size) && !size);
    publish_revision(a->noc);
    assert(advance(a,0)==1);
    draw(a);
    assert(a->media_tex[slot]==texture && pane_layer(a->pane)==PRESENT_PHOTO && pixel(a,160,275)==OLD_PIXEL);
    unsigned sql=0;
    assert(sqlite3_trace_v2(a->store.db,SQLITE_TRACE_STMT,count_sql,&sql)==SQLITE_OK);
    assert(advance(a,0)>=0);
    draw(a);
    assert(!sql);
    assert(sqlite3_trace_v2(a->store.db,0,NULL,NULL)==SQLITE_OK);
  }
  if (dismiss || closed) {
    tap_control(a,ELEM_PHOTO_DONE);
    assert(layer->moving && layer->dismiss==ELEM_PHOTO_DONE);
    advance_effects(a,layer->start+RF_DISMISS_MS/(closed ? 1 : 2));
    draw(a);
    if (dismiss) assert(pixel(a,160,275+layer->offset)==OLD_PIXEL);
    else assert(!pane_layer(a->pane) && media_cache_find(a,key)==slot);
  }
  SDL_Rect done={0};
  if (held) {
    assert(box_for(a,ELEM_PHOTO_DONE,&done));
    route_pointer(a,0,done.x+done.w/2,done.y+done.h/2,0);
    assert(a->captured==a->pane && a->pane->down);
  }
  if (coalesced) {
    ready_photo(a,source,NULL,0);
    assert(advance(a,0)==1 && media_failed(a,key));
  }
  int last_photo_y=275+layer->offset;
  if (released) {
    SDL_Event hidden={.type=SDL_APP_WILLENTERBACKGROUND};
    assert(SDL_PushEvent(&hidden)==1 && advance(a,0)==0);
    assert(media_cache_find(a,key)<0 && pane_layer(a->pane)==PRESENT_PHOTO);
  }
  if (evicted) {
    for (int i=0; i<MEDIA_CACHE; ++i) {
      unsigned char *rgba=calloc(4,1);
      char unrelated[32];
      assert(rgba && snprintf(unrelated,sizeof unrelated,"unrelated-%d",i)>0);
      assert(media_cache_put(a,unrelated,rgba,1,1)>=0);
    }
    assert(media_cache_find(a,key)<0 && pane_layer(a->pane)==PRESENT_PHOTO);
  }
  /* Restore compressed bytes, then revoke the source. In coalesced mode
   * there is no UI notification until a fresh source already exists. */
  if (source) assert(rf_asset_photo_save(&a->store,&asset,image,sizeof image-1,4,RF_ORIGINAL_BYTES,source));
  if (backfill_denied) {
    assert(sqlite3_exec(a->store.db,"INSERT INTO noc_history_jobs(module,id,stamp) "
        "SELECT module,id,time FROM threads WHERE module=1",NULL,NULL,NULL)==SQLITE_OK);
    rf_noc_worker_select(a->noc,RF_MESS,"!elsewhere:fixture.test");
    assert(advance(a,0)>=0);
    unsigned revision=rf_noc_worker_revision(a->noc);
    RFHistoryChange change;
    RFNoc denied={.origin="photo-denied-fixture"};
    assert(backfill_turn(a->noc,&denied,&a->store,&change) && !change.id[0] && !change.more);
    assert(rf_noc_worker_revision(a->noc)==revision); /* No unrelated projection redraw. */
  } else image_metadata(a,!dismiss && !coalesced,0);
  size_t size;
  assert(!rf_asset_read(&a->store,&asset,5,&size) && !size);
  assert(!rf_asset_photo_acquire(&a->store,&asset));
  if (coalesced || dismiss) image_metadata(a,0,1);
  int64_t fresh=rf_asset_photo_acquire(&a->store,&asset);
  assert(!rf_asset_photo_save(&a->store,&asset,image,sizeof image-1,6,RF_ORIGINAL_BYTES,source));
  assert(!rf_asset_read(&a->store,&asset,6,&size) && !size);
  if (source) ready_photo(a,source,image,sizeof image-1);
  if (foreground || released) {
    SDL_Event resumed={.type=SDL_APP_DIDENTERFOREGROUND};
    assert(SDL_PushEvent(&resumed)==1);
  } else if (!backfill_denied) publish_revision(a->noc);
  if (backfill_denied) {
    SDL_Event wake;
    assert(SDL_PeepEvents(&wake,1,SDL_PEEKEVENT,a->noc->wake_event,a->noc->wake_event)==1);
  }
  assert(advance(a,0)==1);
  draw(a);
  assert(pane_layer(a->pane)!=PRESENT_PHOTO && !layer->dismiss && !layer->moving);
  assert(media_cache_find(a,key)<0 && pixel(a,160,last_photo_y)!=OLD_PIXEL && !media_failed(a,key));
  if (held) {
    assert(!a->captured && !a->pane->down);
    route_pointer(a,2,done.x+done.w/2,done.y+done.h/2,0);
    assert(a->pane->screen==DETAIL && !pane_layer(a->pane));
  }
  if (fresh) {
    assert(fresh>source);
    ready_photo(a,source,NULL,0);
    (void)advance(a,0);
    assert(!media_failed(a,key));
    assert(rf_asset_photo_save(&a->store,&asset,replacement,sizeof replacement-1,7,RF_ORIGINAL_BYTES,fresh));
    open_photo(a);
    assert(media_cache_find(a,key)<0); /* Reopening cannot resurrect a retired texture. */
    ready_photo(a,fresh,replacement,sizeof replacement-1);
    assert(advance(a,0)==1);
    advance_effects(a,layer->start+RF_PRESENT_MS);
    draw(a);
    assert(pane_layer(a->pane)==PRESENT_PHOTO && pixel(a,160,275)==NEW_PIXEL);
  }

finish:
  release_textures(a);
  chat_clear(a->pane);
  rf_noc_worker_close(a->noc);
  rf_store_close(&a->store);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(window);
  free(a);
  SDL_Quit();
  puts("photo-refresh-test ok");
  return 0;
}
