#define SDL_MAIN_HANDLED
#define main helm_main
#include "../../shared/main.c"
#undef main
#define RF_TEST_BENCH_PHOTO 1
#include "../bench_photo.h"

#include <assert.h>

static void tap_point(App *a,SDL_Rect box,int id)
{
  int x=box.x+box.w/2,y=box.y+box.h/2;
  assert(hit(a,x,y)==id);
  route_pointer(a,0,x,y,0);
  route_pointer(a,2,x,y,0);
}

static void tap_control(App *a,int id)
{
  SDL_Rect box;
  assert(box_for(a,id,&box));
  tap_point(a,box,id);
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

static int count_photo_sql(unsigned kind,void *ctx,void *stmt,void *sql)
{
  (void)kind; (void)stmt; (void)sql;
  ++*(unsigned *)ctx;
  return 0;
}

static void check_photo(App *a,int row,const char *room,int w,int h,Uint32 color,
                        int (*chat)(App *),int (*opened)(App *))
{
  tap_control(a,ELEM_ROWS+row);
  settle_route(a);
  assert(chat(a));
  char key[MEDIA_KEY_SIZE];
  assert(!rf_media_key_of(key,sizeof key,room,BENCH_PHOTO_EVENT,-1));
  int i=media_cache_find(a,key);
  assert(i>=0 && a->media_w[i]==w && a->media_h[i]==h);
  SDL_Texture *texture=a->media_tex[i];
  SDL_Rect target;
  assert(bench_photo_point(a,&target));
  int first=a->pane->win_first, count=a->pane->win_n;
  double pos=a->pane->lv.pos;
  SDL_Rect fit=chat_fit((SDL_Rect){0,NAV_BAR_H,a->width,a->height-NAV_BAR_H-6},w,h);
  int x=fit.x+fit.w/4,y=fit.y+fit.h/4;
  unsigned sql=0;
  assert(sqlite3_trace_v2(a->store.db,SQLITE_TRACE_STMT,count_photo_sql,&sql)==SQLITE_OK);
  for (int reopen=0;reopen<2;reopen++) {
    tap_point(a,target,ELEM_ROWS+(int)a->pane->count-1);
    assert(pane_layer(a->pane)==PRESENT_PHOTO && !a->pane->reader.text);
    assert(advance(a,0)==1);
    RFPresentation *layer=&a->pane->presentation;
    assert(layer->moving && layer->offset==a->height && !opened(a));
    advance_effects(a,layer->start+RF_PRESENT_MS/2);
    assert(layer->offset>0 && y+layer->offset<a->height);
    draw(a);
    assert(opened(a) && pixel(a,x,y+layer->offset)==color);
    advance_effects(a,layer->start+RF_PRESENT_MS);
    draw(a);
    assert(!layer->moving && !layer->offset && opened(a));
    assert(pixel(a,x,y)==color);

    SDL_Rect done,header={a->width-80,0,72,NAV_BAR_H};
    assert(box_for(a,ELEM_PHOTO_DONE,&done) && SDL_RectEquals(&done,&header));
    tap_point(a,done,ELEM_PHOTO_DONE);
    assert(layer->moving && layer->dismiss==ELEM_PHOTO_DONE && a->pane->photo[0]);
    advance_effects(a,layer->start+RF_DISMISS_MS/2);
    draw(a);
    assert(layer->offset>0 && y+layer->offset<a->height && a->pane->photo[0]);
    assert(pixel(a,x,y+layer->offset)==color);
    advance_effects(a,layer->start+RF_DISMISS_MS);
    assert(!layer->moving && !layer->offset && !a->pane->photo[0]);
    assert(advance(a,0)==1);
    draw(a);
    assert(pixel(a,x,y)!=color && chat(a));
    assert(a->pane->win_first==first && a->pane->win_n==count && a->pane->lv.pos==pos);
    assert(media_cache_find(a,key)==i && a->media_tex[i]==texture && !sql);
  }
  assert(sqlite3_trace_v2(a->store.db,0,NULL,NULL)==SQLITE_OK);
  tap_control(a,ELEM_BACK);
  settle_route(a);
  assert(a->pane->workspace==CHAT_LIST && a->pane->count==3);
}

int main(void)
{
  assert(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER));
  (void)SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"linear");
  SDL_Window *window=SDL_CreateWindow("Offline photo fixture",0,0,320,548,SDL_WINDOW_HIDDEN);
  assert(window);
  App *a=calloc(1,sizeof *a);
  assert(a);
  a->window=window;
  a->renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
  assert(a->renderer);
  a->pane=&a->panes[HOME];
  a->networked=a->animate_feedback=1; /* Committed replica UI, no worker. */
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK);
  assert(rf_noc_outbox_init(&a->store));
  assert(sqlite3_exec(a->store.db,
    "INSERT INTO threads(module,id,time,title,provider,kind) VALUES"
    "(1,'bench-mess-001',3,'Synthetic observatory crew','imessage','group'),"
    "(1,'bench-mess-002',2,'Synthetic conversation 002','imessage','group'),"
    "(1,'bench-mess-003',1,'Synthetic conversation 003','imessage','group');",
    NULL,NULL,NULL)==SQLITE_OK);
  a->media_mounted=1;
  assert(!bench_photo_seed(a) && !a->media_clock);
  a->media_mounted=0;
  assert(bench_photo_seed(a));
  apply_theme(a,&rf_after_hours);
  layout(a,window);
  draw(a);
  tap_control(a,ELEM_MESS);
  settle_route(a);
  assert(a->pane->workspace==MESS_MENU);
  tap_control(a,ELEM_ROWS);
  settle_route(a);
  assert(a->pane->workspace==CHAT_LIST && a->pane->count==3);
  check_photo(a,1,"bench-mess-002",256,192,0xd85d39,bench_photo_small_chat,bench_photo_small_open);
  check_photo(a,2,"bench-mess-003",1024,768,0x4379df,bench_photo_large_chat,bench_photo_large_open);
  release_textures(a);
  for (int i=0;i<MEDIA_CACHE;i++) assert(!a->media_tex[i]);
  chat_clear(&a->panes[WORKSPACE_DEPTH+1]);
  rf_store_close(&a->store);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(window);
  free(a);
  SDL_Quit();
  puts("bench-photo-test ok");
  return 0;
}
