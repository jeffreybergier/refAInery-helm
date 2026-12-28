#define SDL_MAIN_HANDLED
#define RF_NOC_CLIENT 1
#define RF_HELM_MEDIA 1
#include <assert.h>
#define main helm_main
#include "../../shared/main.c"
#undef main

static void choose(App *app,RFMediaLineKind kind,int value)
{
  prepare_rows(app);
  RFMediaPane *v=app->pane->media;
  assert(v);
  for (int i=0;i<v->n;i++) {
    if (v->lines[i].kind!=kind || v->lines[i].value!=value) continue;
    activate_control(app,ELEM_ROWS+i);
    return;
  }
  assert(!"expected media control is missing");
}

static void address(App *app,const char *expected)
{
  char url[RF_URL_SIZE];
  assert(navigation_url(app->pane,url) && !strcmp(url,expected));
}

static void fixture(RFMediaStore *store,RFMediaDisk *disk)
{
  RFMediaRow rows[]={
    {.key={"rec","ytp_mix"},.entry.label.title="Mixed playlist",.entry_count=2,.refresh=RF_MEDIA_REFRESH_CURRENT},
    {.key={"rec","ytv_song"},.entry={.label={.item={"rec","ytv_song"},.title="Local video"},
      .duration_ms=600000,.bookmark_ms=120000,.viewing_basis="0:0"}},
    {.key={"rec","yte_first"},.playlist={"rec","ytp_mix"},.entry.label.item={"rec","ytv_song"}},
    {.key={"rec","yte_second"},.playlist={"rec","ytp_mix"},.entry.label.item={"rec","ytv_song"},.ordinal=1},
    {.key={"rec","ytv_song"},.device_playable=1,.entry={.label={.item={"rec","ytv_song"},.title="Local video"},
      .copy={.item={"rec","ytv_song"},.representation={"rec","rcf_song"},.revision="rv_one",.mime="video/mp4",.bytes=4}}}
  };
  RFMediaTable tables[]={RF_MEDIA_PLAYLISTS,RF_MEDIA_ITEMS,RF_MEDIA_OCCURRENCES,RF_MEDIA_OCCURRENCES,RF_MEDIA_DEVICE_COPIES};
  RFMediaChange changes[SDL_arraysize(rows)];
  for (size_t i=0;i<SDL_arraysize(rows);i++) changes[i]=(RFMediaChange){.table=tables[i],.key=rows[i].key,.row=&rows[i]};
  rows[2].entry.occurrence=rows[2].occurrence=rows[2].key;
  rows[3].entry.occurrence=rows[3].occurrence=rows[3].key;
  assert(rf_media_store_apply(store,changes,SDL_arraysize(changes),NULL)==RF_MEDIA_OK);
  RFMediaCopy *copy=&rows[4].entry.copy;
  assert(rf_media_disk_write(disk,copy,0,"test",4)==RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk,copy)==RF_MEDIA_OK);
}

// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-020, RF-SWT-MEDIA-HELM-021, scope=range_start, role=Test)
static void navigate_and_play(App *app)
{
  activate_control(app,ELEM_REC);
  address(app,"/rec");
  choose(app,MV_ROUTE,LINK_REC_NEWS);
  address(app,"/rec/news");
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_YOUTUBE);
  choose(app,MV_ROW,0);
  address(app,"/rec/youtube/playlists/rec/ytp_mix");
  choose(app,MV_ROW,2);
  address(app,"/rec/media/rec/ytv_song");
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
  choose(app,MV_QUEUE,0);
  address(app,"/rec/now-playing");
  rf_media_host_pump(0);
  rf_media_host_pump(1);
  rf_media_session_view(app->media_session,&current);
  assert(current.count==2 && current.index==1);
  assert(current.entry && !strcmp(current.entry->occurrence.id,"yte_second"));
  app->slide=0;
  app->media_next_poll=SDL_GetTicks();
  media_update(app);
  prepare_rows(app);
  media_place_surface(app);
  assert(app->media_surface.visible);
  const int y=app->media_surface.y;
  app->pane->lv.pos=60;
  media_place_surface(app);
  assert(app->media_surface.visible && app->media_surface.y==y); /* controls may scroll, not video */
  activate_control(app,ELEM_BACK);
  address(app,"/rec/media/rec/ytv_song");
  media_place_surface(app);
  assert(!app->media_surface.visible);
  rf_media_session_view(app->media_session,&current);
  assert(current.index==1 && current.count==2);
  activate_control(app,ELEM_MEDIA_NOW);
  address(app,"/rec/now-playing");
  choose(app,MV_TRANSPORT,RF_MEDIA_STOP);
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
}
// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-020, RF-SWT-MEDIA-HELM-021, scope=range_end)

int main(void)
{
  /* Runner must explicitly supply a disposable native storage root. */
  assert(getenv("RF_MEDIA_TEST_STORAGE") && getenv("XDG_STATE_HOME"));
  assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)==0);
  App *app=calloc(1,sizeof *app);
  assert(app);
  app->pane=app->panes;
  app->networked=1;
  app->media_foreground=1;
  app->window=SDL_CreateWindow("media flow",0,0,360,600,SDL_WINDOW_HIDDEN);
  assert(app->window);
  app->renderer=SDL_CreateRenderer(app->window,-1,SDL_RENDERER_SOFTWARE);
  assert(app->renderer);
  app->theme=&rf_after_hours;
  layout(app,app->window);
  RFMediaDisk *disk=NULL;
  RFMediaStore *projector=NULL;
  assert(rf_store_open(&app->store,":memory:")==SQLITE_OK);
  assert(rf_media_disk_open(&disk,"ui-fixture")==RF_MEDIA_OK);
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  fixture(projector,disk);
  rf_media_store_close(projector);
  assert(rf_media_store_open(&app->media_store,&app->store,NULL)==RF_MEDIA_OK);
  assert(rf_media_host_mount("ui-fixture")==RF_MEDIA_OK);
  app->media_mounted=1;
  assert(rf_media_session_open(&app->media_session,media_observe,app)==RF_MEDIA_OK);
  navigate_and_play(app);
  media_stop(app);
  assert(media_drain(app));
  rf_media_disk_close(disk);
  rf_store_close(&app->store);
  for (int i=0;i<=LAST_DEPTH;i++) {
    free(app->panes[i].media);
    free(app->panes[i].rec.menu);
  }
  ghost_clear(&app->ghost);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
}
