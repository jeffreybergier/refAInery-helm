#define SDL_MAIN_HANDLED
#ifndef RF_NOC_CLIENT
#define RF_NOC_CLIENT 1
#endif
#include <SDL.h>
#include <assert.h>
#define main helm_main
#include "../shared/main.c"
#undef main
#define SRC "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define CHILD "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define ITEM "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
// @relation(RF-SWT-REC-006, scope=line, role=Test)
int main(void)
{
  assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)==0);
  App *a=calloc(1,sizeof *a); assert(a);
  a->pane=a->panes; a->networked=a->writable=1;
  a->window=SDL_CreateWindow("rec",0,0,360,600,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  a->theme=&rf_after_hours; layout(a,a->window);
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK && rf_noc_outbox_init(&a->store));
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_sources VALUES(0,'" SRC "','News',1,0,100);"
    "INSERT INTO rec_items VALUES(0,'" ITEM "','" SRC "',100,'Story','Author','','','full','ref',0);"
    "INSERT INTO rec_bodies VALUES('ref','# Hello',7);INSERT INTO rec_state VALUES(0,'configured',NULL)",NULL,NULL,NULL)==SQLITE_OK);
  SDL_Rect rec=card_box(a,2), mess=card_box(a,0), floor=card_box(a,1);
  assert(abs(rec.h-mess.h)<=1 && abs(rec.h-floor.h)<=1 && floor.y+floor.h<rec.y);
  assert(hit(a,rec.x+20,rec.y+10)==ELEM_REC);
  for (int dark=0;dark<2;++dark) {
    const RFTheme *theme=dark ? &rf_after_hours : &rf_cleanroom;
    rf_factory_draw(&a->factory,a->renderer,theme,2,rec,24);
    SDL_Surface *atlas=a->factory.surface;
    assert(atlas && atlas->h==3*460);
    size_t bytes=(size_t)atlas->pitch*460;
    const char *rooms=atlas->pixels;
    assert(memcmp(rooms,rooms+2*bytes,bytes) && memcmp(rooms+bytes,rooms+2*bytes,bytes));
  }
  rf_factory_clear(&a->factory);
  activate_control(a,ELEM_REC); prepare_rows(a);
  assert(a->pane->module==RF_REC && a->pane->count==4);
  SDL_Rect bar=toolbar_box(a);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS+1); prepare_rows(a);
  assert(a->pane->count==1);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(a->pane->workspace==REC_READER && a->pane->rec.document.count);
  char url[RF_URL_SIZE]; assert(navigation_url(a->pane,url) && !strcmp(url,"/rec/items/" ITEM));
  int queued,unknown,failed;
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==1);
  activate_control(a,ELEM_REC_READ);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==2);
  activate_control(a,ELEM_BACK);assert(a->pane->workspace==REC_ITEMS);
  a->writable=0;
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(!a->pane->rec.seen && a->pane->rec.loaded);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==2);
  activate_control(a,ELEM_BACK); activate_control(a,ELEM_BACK);
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_folders VALUES(0,'" SRC "','parent','日本',''),"
    "(0,'" SRC "','" CHILD "','News','parent');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<5000) "
    "INSERT INTO rec_items SELECT 0,printf('%064x',i),'" SRC "',100,'Story','','','','full','ref',0 FROM n",NULL,NULL,NULL)==SQLITE_OK);
  rec_invalidate(a); prepare_rows(a);
  assert(a->pane->count==6 && a->pane->rec.rows[0].unread==5001);
  assert(!strcmp(a->pane->rec.rows[3].title,"日本") && !strcmp(a->pane->rec.rows[4].title,"日本 / News"));
  assert(a->pane->rec.rows[4].unread==5001);
  a->writable=1;
  activate_control(a,ELEM_ROWS+4);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_REC_READ);
  a->pane->lv.pos=4000*60; prepare_rows(a);
  assert(a->pane->count==5001 && a->pane->rec.n<=RF_PAGE_MAX);
  assert(rec_position(&a->store,CHILD,a->pane->rec.rows[4000-a->pane->rec.first].id)==4000);
  assert(sqlite3_exec(a->store.db,"UPDATE rec_items SET stamp=200 WHERE id='" ITEM "'",NULL,NULL,NULL)==SQLITE_OK);
  ++a->sync.rec_revision; prepare_rows(a);
  assert(a->pane->lv.pos==4001*60);
  for (int i=0;i<=READER_DEPTH;++i) rf_markdown_clear(&a->panes[i].rec.document);
  rf_store_close(&a->store); SDL_DestroyRenderer(a->renderer); SDL_DestroyWindow(a->window); free(a); SDL_Quit();
  puts("rec-view-test ok");
}
