#ifndef HELM_BENCH_PHOTO_H
#define HELM_BENCH_PHOTO_H
#if !(defined(RF_REC_BENCHMARK) && defined(RF_BENCH_EXTRAS)) && !defined(RF_TEST_BENCH_PHOTO)
#error bench_photo.h is only for HELMbench extras or its host fixture test
#endif
#if !defined(RF_NOC_CLIENT) || !defined(RF_HELM_MEDIA) || defined(RF_IOS_ACCOUNT) || defined(__EMSCRIPTEN__)
#error bench_photo.h requires an offline native fixture build
#endif

#include "../native/noc_media.h"

#define BENCH_PHOTO_EVENT "bench-photo-pattern"
#define BENCH_PHOTO_SMALL_ROOM "bench-mess-002"
#define BENCH_PHOTO_LARGE_ROOM "bench-mess-003"
enum { BENCH_PHOTO_SMALL_ROW=1, BENCH_PHOTO_LARGE_ROW=2 };

typedef struct { const char *room; int w,h; } BenchPhoto;
static const BenchPhoto bench_photos[]={
  {BENCH_PHOTO_SMALL_ROOM,256,192}, {BENCH_PHOTO_LARGE_ROOM,1024,768}
};

static int bench_photo_upload(App *app,const BenchPhoto *photo,int flip)
{
  static const unsigned char colors[][3]={{216,93,57},{67,121,223},{84,187,117},{225,181,63}};
  char key[MEDIA_KEY_SIZE], header[32];
  if (rf_media_key_of(key,sizeof key,photo->room,BENCH_PHOTO_EVENT,-1)) return 0;
  /* Generate P6 entirely in memory. Decode and publish through the real
   * decoder/upload path before any gesture is timed; no worker or cache I/O. */
  int n=snprintf(header,sizeof header,"P6\n%d %d\n255\n",photo->w,photo->h);
  if (n<=0 || (size_t)n>=sizeof header) return 0;
  size_t len=(size_t)n+(size_t)photo->w*photo->h*3;
  unsigned char *bytes=malloc(len),*rgba=NULL;
  if (!bytes) return 0;
  memcpy(bytes,header,(size_t)n);
  unsigned char *pixel=bytes+n;
  for (int y=0;y<photo->h;y++) for (int x=0;x<photo->w;x++,pixel+=3) {
    int tile=2*(y>=photo->h/2)+(x>=photo->w/2);
    memcpy(pixel,colors[tile^flip],3);
  }
  int w,h;
  int ok=rf_media_decode(bytes,len,RF_DECODE_BYTES/4,&rgba,&w,&h);
  free(bytes);
  if (!ok) return 0;
  media_cache_put(app,key,rgba,w,h); /* Takes ownership even on failure. */
  return media_cache_find(app,key)>=0;
}

static int bench_photo_seed(App *app)
{
  if (app->noc || app->media_worker || app->media_session || app->media_mounted) return 0;
  /* Use two previously empty synthetic chats without changing the room order
   * or the original quote/thread fixture. Both have the same text history. */
  sqlite3 *db=app->store.db;
  if (sqlite3_exec(db,
    "WITH RECURSIVE history(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM history WHERE i<126) "
    "INSERT INTO entries(module,thread,id,time,author,body,from_me) "
    "SELECT 1,t.id,printf('bench-photo-note-%03d',i),1704067200+i,"
    "CASE WHEN i%2 THEN 'Observer' ELSE 'Survey crew' END,"
    "printf('Shift %03d: Log the readings at ridge marker %03d.',i,i*7),i%2 "
    "FROM threads t CROSS JOIN history WHERE t.module=1 "
    "AND t.id IN ('" BENCH_PHOTO_SMALL_ROOM "','" BENCH_PHOTO_LARGE_ROOM "');",
    NULL,NULL,NULL)!=SQLITE_OK || sqlite3_changes(db)!=252) return 0;
  for (size_t i=0;i<SDL_arraysize(bench_photos);i++) {
    const char *room=bench_photos[i].room,*name="[Image]";
    if (rf_store_entry(&app->store,RF_MESS,room,BENCH_PHOTO_EVENT,1704067502,"Observer",name)!=SQLITE_OK ||
        rf_store_entry_meta(&app->store,RF_MESS,room,BENCH_PHOTO_EVENT,0,0,"","image",name,1,"","")!=SQLITE_OK ||
        !bench_photo_upload(app,&bench_photos[i],(int)i)) return 0;
  }
  return 1;
}

static int bench_photo_slot(const App *app,const BenchPhoto *photo)
{
  char key[MEDIA_KEY_SIZE];
  if (strcmp(app->pane->thread,photo->room) ||
      rf_media_key_of(key,sizeof key,photo->room,BENCH_PHOTO_EVENT,-1)) return -1;
  int i=media_cache_find(app,key);
  return i>=0 && app->media_w[i]==photo->w && app->media_h[i]==photo->h ? i : -1;
}

static int bench_photo_point(App *app,SDL_Rect *out)
{
  const Pane *p=app->pane;
  const RFListView *v=&p->lv;
  if (p->module!=RF_MESS || p->screen!=DETAIL || app_layer(app) || pane_layer(p) ||
      p->pending_n || p->view_root[0] || p->win_first || !p->win_n) return 0;
  int i=bench_photo_slot(app,&bench_photos[0]);
  if (i<0) i=bench_photo_slot(app,&bench_photos[1]);
  const RFEntry *e=p->win_entries; /* Newest event, at the bottom in default chat order. */
  long row=p->count-1, slot=row-v->first;
  if (i<0 || slot<0 || slot>=v->measured || strcmp(e->id,BENCH_PHOTO_EVENT) ||
      strcmp(e->media_kind,"image") || !e->media_available || e->redacted) return 0;
  SDL_Rect clip={0,list_top(app),app->width,list_height(app)};
  int y=clip.y+rf_list_y(v,row,row_height(app))-(int)v->pos;
  SDL_Rect b=chat_bubble(v,(int)slot,e->from_me,app->width,y);
  SDL_Rect image=chat_fit((SDL_Rect){b.x+12,b.y+6+19*v->name[slot],b.w-24,chat_art(e)-4},
                          app->media_w[i],app->media_h[i]);
  return SDL_IntersectRect(&clip,&image,out) &&
    hit(app,out->x+out->w/2,out->y+out->h/2)==ELEM_ROWS+row;
}

static int bench_photo_chat(App *app,int size)
{
  SDL_Rect target;
  return !strcmp(app->pane->thread,bench_photos[size].room) && bench_photo_point(app,&target);
}

static int bench_photo_open(App *app,int size)
{
  const Pane *p=app->pane;
  const BenchPhoto *photo=bench_photos+size;
  SDL_Rect image=chat_fit((SDL_Rect){0,56,app->width,app->height-62},photo->w,photo->h);
  /* Observe the visible part of the shared modal without reading back GPU pixels. */
  return pane_layer(p)==PRESENT_PHOTO && !p->reader.text && !strcmp(p->photo,BENCH_PHOTO_EVENT) &&
    bench_photo_slot(app,photo)>=0 && image.y+p->presentation.offset<app->height;
}

static int bench_photo_small_chat(App *app) { return bench_photo_chat(app,0); }
static int bench_photo_large_chat(App *app) { return bench_photo_chat(app,1); }
static int bench_photo_small_open(App *app) { return bench_photo_open(app,0); }
static int bench_photo_large_open(App *app) { return bench_photo_open(app,1); }
#endif
