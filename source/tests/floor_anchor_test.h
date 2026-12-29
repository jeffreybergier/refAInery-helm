#include "bench_floor_fixture.h"

enum { FLOOR_REPLAY_STEPS=24, FLOOR_REPLAY_MS=400, FLOOR_REPLAY_TRAVEL=298 };

static RFReading floor_replay_reading(App *app)
{
  Pane *p=app->pane;
  RFRange visible=rf_list_range(&p->lv,list_height(app),CHAT_ESTIMATE,total_rows(app));
  CHECK((long)visible.first>=p->lv.first && (long)visible.end<=p->lv.first+p->lv.measured);
  RFReading reading={0};
  capture_reading(p,&reading);
  CHECK(*reading.id);
  return reading;
}

/* The benchmark's fixed 60 Hz drag, then fixed steps until the fling rests.
 * Compare what a viewer sees (top message and pixel inset), not the scroll
 * coordinate, which legitimately includes estimates outside the window. */
static void floor_tail_replay(App *app, int wide, RFReading *reference)
{
  Pane *p=app->pane;
  int area=list_height(app), x=app->width/2, y=list_top(app)+30;
  CHECK(FLOOR_REPLAY_TRAVEL==footer_top(app)-list_top(app)-60);
  if (wide) {
    /* Eagerly measure the whole path as the reference, including the fling.
     * A real cold open must not need this extra work. */
    size_t got=0;
    CHECK(entry_page(app,0,p->win_entries,32,&got)==SQLITE_OK && got==32);
    p->win_n=(int)got;
    chat_measure(app,area,0);
  }
  replay_clock=1000;
  route_pointer(app,0,x,y,0);
  RFReading sample=floor_replay_reading(app);
  if (wide) reference[0]=sample;
  else CHECK(!strcmp(reference[0].id,sample.id) && reference[0].inset==sample.inset);
  for (int step=1;step<=FLOOR_REPLAY_STEPS;step++) {
    int ms=(step*1000+59)/60;
    replay_clock=1000+(Uint32)ms;
    y=list_top(app)+30+ms*FLOOR_REPLAY_TRAVEL/FLOOR_REPLAY_MS;
    route_pointer(app,1,x,y,0);
    prepare_rows(app);
    sample=floor_replay_reading(app);
    if (wide) reference[step]=sample;
    else if (strcmp(reference[step].id,sample.id) || reference[step].inset!=sample.inset) {
      fprintf(stderr,"FLOOR drag at %d ms: expected %s +%d px, got %s +%d px\n",ms,
              reference[step].id,reference[step].inset,sample.id,sample.inset);
      CHECK(0);
    }
  }
  route_pointer(app,2,x,y,0);
  CHECK(p->lv.fling);
  RowCtx rc={.app=app};
  RFListModel model=make_model(&rc);
  for (int i=0;i<240 && p->lv.fling;i++) {
    rf_list_physics(&p->lv,&model,area,1.0/60);
    prepare_rows(app);
    sample=floor_replay_reading(app);
  }
  CHECK(!p->lv.fling);
  if (wide) reference[FLOOR_REPLAY_STEPS+1]=sample;
  else CHECK(!strcmp(reference[FLOOR_REPLAY_STEPS+1].id,sample.id) &&
             reference[FLOOR_REPLAY_STEPS+1].inset==sample.inset);
  replay_clock=0;
}

static void check_floor_anchor_replay(void)
{
  CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)==0);
  App *app=calloc(1,sizeof *app);
  CHECK(app);
  app->window=SDL_CreateWindow("FLOOR drag replay",0,0,320,548,SDL_WINDOW_HIDDEN);
  CHECK(app->window);
  app->renderer=SDL_CreateRenderer(app->window,-1,SDL_RENDERER_SOFTWARE);
  CHECK(app->renderer);
  CHECK(rf_store_open(&app->store,":memory:")==SQLITE_OK);
  CHECK(!sqlite3_exec(app->store.db,"CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,cursor TEXT,older INT,tier INT)",NULL,NULL,NULL));
  CHECK(bench_floor_seed(&app->store));
  app->pane=&app->panes[HOME];
  app->theme=&rf_after_hours;
  app->networked=1;
  layout_surface(app,320,548,0);
  activate_control(app,ELEM_FLOOR);
  CHECK(app->leaf==LIST && !strcmp(app->pane->smodel.units[0].key,BENCH_GOAL));
  RFReading reference[FLOOR_REPLAY_STEPS+2];
  for (int wide=1;wide>=0;wide--) {
    activate_control(app,ELEM_ROWS);
    CHECK(app->leaf==DETAIL && !strcmp(app->pane->thread,BENCH_ROOT));
    app->slide=app->entering=0;
    prepare_rows(app);
    floor_tail_replay(app,wide,reference);
    activate_control(app,ELEM_BACK);
    CHECK(app->leaf==LIST);
    CHECK(rf_store_reading(&app->store,RF_FLOOR,BENCH_ROOT,&(RFReading){0},1)==SQLITE_OK);
  }
  chat_clear(&app->panes[DETAIL]);
  rf_session_clear(&app->panes[LIST].smodel);
  rf_store_close(&app->store);
  rf_ui_purge(&app->ui);
  rf_factory_clear(&app->factory);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
}
