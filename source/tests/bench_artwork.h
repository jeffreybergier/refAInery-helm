/* Offline v13 only. Model the two foreground cache paths, not a sync worker.
 * The render thread owns textures; only the decoder touches its connection. */
#if !defined(RF_REC_BENCHMARK) || !defined(RF_BENCH_LARGE) || defined(RF_IOS_ACCOUNT)
#error Artwork fixtures require the isolated large benchmark
#endif
#include "media_lane.h"
#include "image_pipeline.h"

enum { ART_QUEUE, ART_ALL, ART_CATALOG, ART_PLAYLIST };
typedef struct {
  RFAsset asset;
  unsigned char *rgba;
  int width,height,speculative;
} BenchImage;
static struct {
  RFStore reader;
  sqlite3_int64 bytes,variant_bytes;
  int variants,misses;
  SDL_Thread *thread;
  SDL_mutex *lock;
  SDL_cond *wake;
  int stop;
  Uint32 wake_event;
  /* [0,ready) holds results. Keep the in-flight key in the queue for
   * deduplication. Limit decoded handoff to four images, even on fast hosts. */
  BenchImage jobs[32];
  int count,ready,reading;
  unsigned podcast,youtube,errors,draws[4],attempts[4];
} bench_art;

static void bench_art_draw(int surface,int loaded)
{
  bench_art.attempts[surface]++;
  if (loaded) bench_art.draws[surface]++;
}

static void bench_art_lock(void)
{
  Uint64 start=SDL_GetPerformanceCounter();
  SDL_LockMutex(bench_art.lock);
  art_elapsed(ART_LOCK,start);
}

static void bench_art_reset_ahead(void)
{
  if (!bench_art.thread) return;
  bench_art_lock();
  for (int i=bench_art.count-1;i>=bench_art.ready+bench_art.reading;--i) {
    if (!bench_art.jobs[i].speculative) continue;
    memmove(bench_art.jobs+i,bench_art.jobs+i+1,(size_t)(--bench_art.count-i)*sizeof *bench_art.jobs);
  }
  SDL_UnlockMutex(bench_art.lock);
}

static int bench_art_request(const char *room,const char *event,int speculative)
{
  if (!bench_art.thread || strlen(event)>=sizeof bench_art.jobs[0].asset.event ||
      strlen(room)>=sizeof bench_art.jobs[0].asset.room) return 0;
  bench_art_lock();
  int i=0;
  for (;i<bench_art.count;i++) {
    RFAsset *key=&bench_art.jobs[i].asset;
    if (!strcmp(key->room,room) && !strcmp(key->event,event)) break;
  }
  /* Video uses four admission slots in the native worker; the podcast
   * queue has 32. A full queue is retried by the next visible-row pass. */
  int ok=i<(int)SDL_arraysize(bench_art.jobs) && (*room || i<(speculative ? 3 : 4));
  if (ok && i==bench_art.count) {
    BenchImage *image=&bench_art.jobs[bench_art.count++];
    *image=(BenchImage){.asset.part=*room ? -1 : RF_ART_PART,.speculative=speculative};
    strcpy(image->asset.room,room);
    strcpy(image->asset.event,event);
    SDL_CondSignal(bench_art.wake);
  }
  if (ok && !speculative) bench_art.jobs[i].speculative=0;
  SDL_UnlockMutex(bench_art.lock);
  return ok;
}

static int bench_art_decode(void *unused)
{
  (void)unused;
  SDL_LockMutex(bench_art.lock);
  for (;;) {
    while (!bench_art.stop && (bench_art.ready==bench_art.count || bench_art.ready==4))
      SDL_CondWait(bench_art.wake,bench_art.lock);
    if (bench_art.stop) break;
    int next=bench_art.ready;
    while (next<bench_art.count && bench_art.jobs[next].speculative) ++next;
    if (next==bench_art.count) next=bench_art.ready;
    BenchImage image=bench_art.jobs[next];
    memmove(bench_art.jobs+bench_art.ready+1,bench_art.jobs+bench_art.ready,
            (size_t)(next-bench_art.ready)*sizeof image);
    bench_art.jobs[bench_art.ready]=image;
    bench_art.reading=1;
    SDL_UnlockMutex(bench_art.lock);
    size_t size=0;
    Uint64 start=SDL_GetPerformanceCounter();
#ifdef RF_BENCH_PREPARED
    int role,ready;
    int64_t ticket;
    char *bytes=rf_variant_read(&bench_art.reader,&image.asset,time(NULL),&size,&ticket,&role,&ready);
    if (!ready || !bytes) ++bench_art.misses;
#else
    char *bytes=rf_asset_read(&bench_art.reader,&image.asset,time(NULL),&size);
#endif
    art_elapsed(ART_READ,start);
    start=SDL_GetPerformanceCounter();
#ifdef RF_BENCH_PREPARED
    if (bytes && ready) (void)rf_media_decode((unsigned char *)bytes,size,RF_CHAT_EDGE*RF_CHAT_EDGE,
                                              &image.rgba,&image.width,&image.height);
#else
    if (bytes && image.asset.part==-1)
      (void)rf_podcast_decode((unsigned char *)bytes,size,512u*512u,&image.rgba,&image.width,&image.height);
    else if (bytes && rf_media_decode((unsigned char *)bytes,size,512u*512u,&image.rgba,&image.width,&image.height))
      rf_media_thumbnail(image.rgba,&image.width,&image.height);
#endif
    art_elapsed(ART_DECODE,start);
    free(bytes);
    SDL_LockMutex(bench_art.lock);
    bench_art.reading=0;
    bench_art.jobs[bench_art.ready++]=image;
    SDL_UnlockMutex(bench_art.lock);
    SDL_Event event={.type=bench_art.wake_event};
    SDL_PushEvent(&event);
    SDL_LockMutex(bench_art.lock);
  }
  SDL_UnlockMutex(bench_art.lock);
  return 0;
}

static int bench_art_take(BenchImage *image)
{
  bench_art_lock();
  int ok=bench_art.ready>0;
  if (ok) {
    *image=bench_art.jobs[0];
    --bench_art.ready;
    memmove(bench_art.jobs,bench_art.jobs+1,(size_t)--bench_art.count*sizeof *image);
    SDL_CondSignal(bench_art.wake);
  }
  SDL_UnlockMutex(bench_art.lock);
  return ok;
}

/* Use the same cache insertion functions as the networked UI. A successful
 * take with no video result means the podcast texture was handled here. */
static RFMediaResult bench_art_receive(App *app,RFMediaKey *key,unsigned char **pixels,int *w,int *h)
{
  BenchImage image;
  if (!bench_art_take(&image)) return RF_MEDIA_EMPTY;
  if (image.asset.part==-1) {
    char cache_key[MEDIA_KEY_SIZE];
    if (!image.rgba || rf_media_key_of(cache_key,sizeof cache_key,image.asset.room,image.asset.event,RF_POD_PREVIEW)) {
      free(image.rgba);
      bench_art.errors++;
    } else if (media_cache_put(app,cache_key,image.rgba,image.width,image.height)<0) bench_art.errors++;
    else bench_art.podcast++;
    return RF_MEDIA_OK;
  }
  rf_media_wire_set_key(key,image.asset.event);
  *pixels=image.rgba; *w=image.width; *h=image.height;
  if (!image.rgba) bench_art.errors++;
  return RF_MEDIA_OK;
}

static void bench_art_stop(void)
{
  if (bench_art.thread) {
    SDL_LockMutex(bench_art.lock);
    bench_art.stop=1;
    SDL_CondSignal(bench_art.wake);
    SDL_UnlockMutex(bench_art.lock);
    SDL_WaitThread(bench_art.thread,NULL);
    bench_art.thread=NULL;
  }
}

static void bench_art_close(void)
{
  bench_art_stop();
  for (int i=0;i<bench_art.ready;i++) free(bench_art.jobs[i].rgba);
  if (bench_art.wake) SDL_DestroyCond(bench_art.wake);
  if (bench_art.lock) SDL_DestroyMutex(bench_art.lock);
  if (bench_art.reader.db) sqlite3_close(bench_art.reader.db);
  memset(&bench_art,0,sizeof bench_art);
}

/* One physical compressed blob per cached key. Cycle a small deterministic
 * palette of original patterns to keep setup off the measured critical path. */
static unsigned char *bench_jpeg(int w,int h,int seed,size_t *size)
{
  unsigned char *rgba=malloc((size_t)w*h*4);
  if (!rgba) return NULL;
#ifdef RF_BENCH_HEAVY
  Uint32 grain=(Uint32)seed+1;
#endif
  for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
    unsigned char *p=rgba+4*(y*w+x);
    int band=((x+y+seed*17)/32)%2;
    p[0]=(unsigned char)(x+seed*23); p[1]=(unsigned char)(y+band*80);
    p[2]=(unsigned char)(seed*43+((x/16)^(y/16))*7); p[3]=255;
#ifdef RF_BENCH_HEAVY
    grain=1664525u*grain+1013904223u;
    for (int c=0;c<3;c++) p[c]=(unsigned char)((p[c]+((grain>>(8*c))&255))/2);
#endif
  }
  unsigned char *jpeg=rf_thumbnail_encode(rgba,w,h,size);
  free(rgba);
  return jpeg;
}

static int bench_art_start(App *app,const char *path,int youtube_count)
{
  if (app->noc || app->media_worker || !path || !*path) return 0;
  sqlite3 *db=app->store.db;
  sqlite3_stmt *insert=NULL;
  int ok=sqlite3_exec(db,"BEGIN;CREATE TEMP TABLE patterns(id INTEGER PRIMARY KEY,jpeg BLOB);",NULL,NULL,NULL)==SQLITE_OK &&
    sqlite3_prepare_v2(db,"INSERT INTO patterns VALUES(?1,?2)",-1,&insert,NULL)==SQLITE_OK;
  for (int i=0;ok && i<32;i++) {
    size_t size=0;
#ifdef RF_BENCH_HEAVY
    int w=336+16*(i%4),h=i<16 ? w : w*9/16;
#else
    int w=i<16 ? 256 : 320,h=i<16 ? 256 : 180;
#endif
    unsigned char *jpeg=bench_jpeg(w,h,i,&size);
    ok=jpeg && sqlite3_bind_int(insert,1,i)==SQLITE_OK &&
      sqlite3_bind_blob(insert,2,jpeg,(int)size,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_step(insert)==SQLITE_DONE && sqlite3_reset(insert)==SQLITE_OK;
    free(jpeg);
  }
  sqlite3_finalize(insert);
  /* Cache both ends of the podcast library, every playlist cover and the
   * complete selected playlist. A journey outside this cache fails closed. */
  if (ok) ok=sqlite3_exec(db,
    "INSERT INTO noc_assets(room,event,part,kind,due) SELECT id,'podart:'||artwork,-1,0,-1 FROM ("
    "SELECT id,artwork,row_number() OVER (ORDER BY id) AS n,count(*) OVER () AS total FROM rec_podcasts "
    "WHERE stage=0 AND id IN (SELECT id FROM rec_items WHERE source IN (SELECT id FROM rec_shows WHERE active=1))) "
#ifdef RF_BENCH_HEAVY
    "WHERE artwork!='' AND (n<=5120 OR n>total-512);",
#else
    "WHERE artwork!='' AND (n<=1024 OR n>total-512);",
#endif
    NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_stmt *covers=NULL;
  if (ok) ok=sqlite3_prepare_v2(db,
    "WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i+1<?1) "
    "INSERT INTO noc_assets(room,event,part,kind,due) SELECT '',printf('rca_%064x',i),-4,0,-1 FROM n;",
    -1,&covers,NULL)==SQLITE_OK && sqlite3_bind_int(covers,1,youtube_count)==SQLITE_OK &&
    sqlite3_step(covers)==SQLITE_DONE && sqlite3_changes(db)==youtube_count;
  sqlite3_finalize(covers);
  if (ok) ok=sqlite3_exec(db,
    "INSERT INTO noc_bytes(id,body) SELECT -a.id,p.jpeg FROM noc_assets a JOIN patterns p "
    "ON p.id=(a.id%16)+16*(a.part=-4) WHERE a.event GLOB 'podart:*' OR a.event GLOB 'rca_*';"
    "UPDATE noc_assets SET content=-id,size=(SELECT length(body) FROM noc_bytes WHERE id=-noc_assets.id) "
    "WHERE event GLOB 'podart:*' OR event GLOB 'rca_*';COMMIT;",NULL,NULL,NULL)==SQLITE_OK;
  if (!ok) { sqlite3_exec(db,"ROLLBACK",NULL,NULL,NULL); return 0; }
  sqlite3_stmt *sum=NULL;
  ok=sqlite3_prepare_v2(db,"SELECT sum(size) FROM noc_assets WHERE event GLOB 'podart:*' OR event GLOB 'rca_*'",
                        -1,&sum,NULL)==SQLITE_OK && sqlite3_step(sum)==SQLITE_ROW;
  if (ok) bench_art.bytes=sqlite3_column_int64(sum,0);
  sqlite3_finalize(sum);
  if (!ok) return 0;
#ifdef RF_BENCH_PREPARED
  /* Same 32 source patterns as v15. Run the production recipe once per
   * pattern, persist one physical derivative per key. Never warm textures. */
  sqlite3_stmt *patterns=NULL,*put=NULL;
  ok=sqlite3_exec(db,"BEGIN",NULL,NULL,NULL)==SQLITE_OK &&
    sqlite3_prepare_v2(db,"SELECT id,jpeg FROM patterns",-1,&patterns,NULL)==SQLITE_OK &&
    sqlite3_prepare_v2(db,"UPDATE noc_variants SET body=?1,version=1 WHERE (-content%16)+16*(role=2)=?2",-1,&put,NULL)==SQLITE_OK;
  while (ok && sqlite3_step(patterns)==SQLITE_ROW) {
    int i=sqlite3_column_int(patterns,0);
    unsigned char *encoded=NULL;
    size_t n=0;
    ok=rf_image_recipe(i<16 ? RF_VARIANT_LIST : RF_VARIANT_VIDEO,sqlite3_column_blob(patterns,1),
       (size_t)sqlite3_column_bytes(patterns,1),&encoded,&n) && n &&
       sqlite3_bind_blob(put,1,encoded,(int)n,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_bind_int(put,2,i)==SQLITE_OK &&
       sqlite3_step(put)==SQLITE_DONE && sqlite3_reset(put)==SQLITE_OK;
    free(encoded);
  }
  sqlite3_finalize(patterns); sqlite3_finalize(put);
  if (!ok || sqlite3_exec(db,"UPDATE noc_assets SET size=size+(SELECT length(body) FROM noc_variants WHERE content=noc_assets.content) "
      "WHERE content<0;COMMIT",NULL,NULL,NULL)!=SQLITE_OK) { (void)sqlite3_exec(db,"ROLLBACK",NULL,NULL,NULL); return 0; }
  sum=NULL;
  ok=sqlite3_prepare_v2(db,"SELECT count(*),sum(length(body)) FROM noc_variants WHERE version=1 AND length(body)>0",-1,&sum,NULL)==SQLITE_OK &&
     sqlite3_step(sum)==SQLITE_ROW;
  if (ok) { bench_art.variants=sqlite3_column_int(sum,0); bench_art.variant_bytes=sqlite3_column_int64(sum,1); }
  sqlite3_finalize(sum);
  if (!ok || bench_art.variants!=6157) return 0;
#endif
  if (sqlite3_exec(db,"DROP TABLE patterns",NULL,NULL,NULL)!=SQLITE_OK) return 0;
  if (sqlite3_open_v2(path,&bench_art.reader.db,SQLITE_OPEN_READWRITE,NULL)!=SQLITE_OK) return 0;
  bench_art.wake_event=SDL_RegisterEvents(1);
  if (bench_art.wake_event==(Uint32)-1) return 0;
  app->media_status.access=RF_ACCESS_CONFIRMED;
  bench_art.lock=SDL_CreateMutex();
  bench_art.wake=SDL_CreateCond();
  if (bench_art.lock && bench_art.wake) bench_art.thread=SDL_CreateThread(bench_art_decode,"Fixture artwork",NULL);
  return bench_art.thread!=NULL;
}
