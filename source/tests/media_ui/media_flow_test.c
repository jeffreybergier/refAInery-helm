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

static int shows(App *app,const char *text)
{
  prepare_rows(app);
  RFMediaPane *v=app->pane->media;
  for (int i=0;i<v->n;++i)
    if (strstr(v->lines[i].title,text) || strstr(v->lines[i].sub,text)) return 1;
  return 0;
}

static void address(App *app,const char *expected)
{
  char url[RF_URL_SIZE];
  assert(navigation_url(app->pane,url) && !strcmp(url,expected));
}

/* Uses the normal shared navigation and a fresh pane stack on a committed replica. */
// @relation(RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-021, scope=range_start, role=Test)
static void occurrence_round_trip(App *app,RFMediaDisk *disk)
{
  RFMediaStore *projector=NULL;
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  RFMediaChange reorder[2]={0};
  RFMediaRow moved[2];
  const RFMediaKey ids[]={{"rec","yte_first"},{"rec","yte_second"}};
  for (size_t i=0;i<SDL_arraysize(moved);i++) {
    assert(rf_media_store_get(projector,RF_MEDIA_OCCURRENCES,&ids[i],&moved[i])==RF_MEDIA_OK);
    moved[i].ordinal=(int64_t)(1-i);
    reorder[i]=(RFMediaChange){.table=RF_MEDIA_OCCURRENCES,.key=ids[i],.row=&moved[i]};
  }
  assert(rf_media_store_apply(projector,reorder,SDL_arraysize(reorder),NULL)==RF_MEDIA_OK);
  rf_media_store_close(projector);
  RFRoute route;
  const char *first="/rec/youtube/occurrences/rec/ytp_mix/yte_first";
  const char *second="/rec/youtube/occurrences/rec/ytp_mix/yte_second";
  assert(!rf_route_parse("/rec/youtube/occurrences/other/ytp_mix/yte_first",&route));
  assert(!rf_route_parse("/rec/youtube/occurrences/rec/ytv_song/yte_first",&route));
  assert(!rf_route_parse("/rec/youtube/occurrences/rec/ytp_mix/ytv_song",&route));
  assert(!rf_route_parse("/rec/youtube/occurrences/rec/ytp_mix/yte_first/extra",&route));
  assert(go(app,HOME));
  assert(rf_route_parse(first,&route));
  assert(navigation_start(app,&route)==1);
  address(app,first);
  assert(shows(app,"Local video"));
  assert(!strcmp(app->pane->media->occurrence.id,"yte_first"));
  assert(go(app,HOME));
  assert(rf_route_parse(second,&route));
  assert(navigation_start(app,&route)==1);
  address(app,second);
  assert(shows(app,"Local video"));
  assert(!strcmp(app->pane->media->occurrence.id,"yte_second"));
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
  choose(app,MV_QUEUE,0);
  rf_media_session_view(app->media_session,&current);
  assert(current.entry && !strcmp(current.entry->occurrence.id,"yte_second"));
  assert(current.index==0); /* Fixture was reordered: the second ID is now first. */
  choose(app,MV_TRANSPORT,RF_MEDIA_STOP);

  assert(go(app,HOME));
  assert(rf_route_parse("/rec/youtube/occurrences/rec/ytp_other/yte_second",&route));
  assert(navigation_start(app,&route)==1);
  assert(shows(app,"Media unavailable"));
  assert(!shows(app,"Local video"));
  assert(go(app,HOME));
  assert(rf_route_parse("/rec/youtube/occurrences/rec/ytp_mix/yte_removed",&route));
  assert(navigation_start(app,&route)==1);
  assert(shows(app,"Media unavailable"));
  assert(go(app,HOME));
  assert(rf_route_parse(second,&route));
  app->media_status.read_denied=1;
  assert(navigation_start(app,&route)==1);
  assert(shows(app,"Media unavailable"));
  assert(!shows(app,"Local video"));
  app->media_status.read_denied=0;
}
// @relation(RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-021, scope=range_end)

static void fixture(RFMediaStore *store,RFMediaDisk *disk)
{
  RFMediaRow rows[]={
    {.key=RF_MEDIA_SYNC_KEY,.basis="0:7",.refresh=RF_MEDIA_REFRESH_BACKOFF,
      .sync_failure=RF_MEDIA_SYNC_NETWORK,.next_eligible_ms=1790000000000LL},
    {.key={"rec","ytp_mix"},.entry.label.title="Mixed playlist",.entry_count=2,
      .refresh=RF_MEDIA_REFRESH_CURRENT,.playlist_kind=RF_MEDIA_PLAYLIST_WATCH_LATER},
    {.key={"rec","ytv_song"},.entry={.label={.item={"rec","ytv_song"},.title="Local video"},
      .duration_ms=600000,.bookmark_ms=120000,.viewing_basis="0:7"}},
    {.key={"rec","yte_first"},.playlist={"rec","ytp_mix"},.entry.label.item={"rec","ytv_song"}},
    {.key={"rec","yte_second"},.playlist={"rec","ytp_mix"},.entry.label.item={"rec","ytv_song"},.ordinal=1},
    {.key={"rec","ytv_song"},.device_playable=1,.entry={.label={.item={"rec","ytv_song"},.title="Local video"},
      .copy={.item={"rec","ytv_song"},.representation={"rec","rcf_song"},.revision="rv_one",.mime="video/mp4",.bytes=4}}},
    {.key={"rec","rcj_song"},.entry.label.item={"rec","ytv_song"},
      .state=RF_MEDIA_JOB_PROCESSING,.done_bytes=4,.total_bytes=4,.total_known=1,.eta_seconds=18},
    {.key={"device","corrupt-job"},.state=RF_MEDIA_JOB_FAILED,.error=RF_MEDIA_CORRUPT,
      .entry={.label={.item={"rec","ytv_unusable"},.title="Unusable video"},.copy={.bytes=4,.revision="rv_broken"}},
      .eta_seconds=-1,.actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_CANCEL)}
  };
  RFMediaTable tables[]={RF_MEDIA_SYNC,RF_MEDIA_PLAYLISTS,RF_MEDIA_ITEMS,RF_MEDIA_OCCURRENCES,
    RF_MEDIA_OCCURRENCES,RF_MEDIA_DEVICE_COPIES,RF_MEDIA_REC_JOBS,RF_MEDIA_DEVICE_JOBS};
  RFMediaChange changes[SDL_arraysize(rows)];
  for (size_t i=0;i<SDL_arraysize(rows);i++) changes[i]=(RFMediaChange){.table=tables[i],.key=rows[i].key,.row=&rows[i]};
  rows[3].entry.occurrence=rows[3].occurrence=rows[3].key;
  rows[4].entry.occurrence=rows[4].occurrence=rows[4].key;
  assert(rf_media_store_apply(store,changes,SDL_arraysize(changes),NULL)==RF_MEDIA_OK);
  RFMediaCopy *copy=&rows[5].entry.copy;
  assert(rf_media_disk_write(disk,copy,0,"test",4)==RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk,copy)==RF_MEDIA_OK);
}

// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-002, RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-011, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-020, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-030, scope=range_start, role=Test)
static void navigate_and_play(App *app)
{
  activate_control(app,ELEM_REC);
  address(app,"/rec");
  choose(app,MV_ROUTE,LINK_REC_DOWNLOADS);
  choose(app,MV_TABLE,RF_MEDIA_DEVICE_JOBS);
  app->media_status.actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_CANCEL);
  choose(app,MV_ROW,0);
  assert(shows(app,"Remove unusable file from This Device"));
  app->media_status.actions=0;
  activate_control(app,ELEM_BACK);
  activate_control(app,ELEM_BACK);
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_NEWS);
  address(app,"/rec/news");
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_HISTORY);
  app->media_status.actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_HISTORY_CLEAR);
  assert(shows(app,"Clear REC history"));
  app->media_status.actions=0;
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_YOUTUBE);
  assert(shows(app,"Watch Later"));
  assert(shows(app,"2 playable"));
  assert(shows(app,"Provider backoff"));
  assert(shows(app,"Network failure"));
  assert(shows(app,"Next sync eligible"));
  choose(app,MV_ROW,0);
  address(app,"/rec/youtube/playlists/rec/ytp_mix");
  choose(app,MV_ROW,2);
  address(app,"/rec/youtube/occurrences/rec/ytp_mix/yte_second");
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
  assert(shows(app,"REC job · Processing"));
  assert(shows(app,"ETA 18 s"));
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
  address(app,"/rec/youtube/occurrences/rec/ytp_mix/yte_second");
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
// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-002, RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-011, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-020, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-027, RF-SWT-MEDIA-HELM-029, scope=range_start, role=Test)
static void capture_live_view_basis(RFMediaStore *store)
{
  RFMediaRow row={0};
  assert(rf_media_store_get(store,RF_MEDIA_ITEMS,&(RFMediaKey){"rec","ytv_song"},&row)==RF_MEDIA_OK);
  RFMediaObservation event={.kind=RF_MEDIA_OBS_PLAYED,.item=row.key,.basis="99:0"};
  rf_media_worker_capture_view(store,&event);
  assert(!strcmp(event.basis,"0:7")); /* a genuinely new play uses the current projection */
  event.kind=RF_MEDIA_OBS_PAUSE;
  strcpy(event.basis,"99:7");
  rf_media_worker_capture_view(store,&event);
  assert(!strcmp(event.basis,"99:7")); /* never adopt an unrelated version within the same epoch */
  strcpy(event.basis,"1:0");
  rf_media_worker_capture_view(store,&event);
  assert(!strcmp(event.basis,"0:7")); /* worker must check the acknowledged predecessor */
}
// @relation(RF-SWT-MEDIA-HELM-027, RF-SWT-MEDIA-HELM-029, scope=range_end)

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
  capture_live_view_basis(projector);
  rf_media_store_close(projector);
  assert(rf_media_store_open(&app->media_store,&app->store,NULL)==RF_MEDIA_OK);
  assert(rf_media_host_mount("ui-fixture")==RF_MEDIA_OK);
  app->media_mounted=1;
  assert(rf_media_session_open(&app->media_session,media_observe,app)==RF_MEDIA_OK);
  navigate_and_play(app);
  occurrence_round_trip(app,disk);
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
