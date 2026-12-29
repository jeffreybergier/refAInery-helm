#define SDL_MAIN_HANDLED
#define RF_NOC_CLIENT 1
#define RF_HELM_MEDIA 1
#include <assert.h>
#include <unistd.h>
#include <sys/stat.h>
#define main helm_main
#include "../../native/media_storage.h"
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

static void player_tap(App *app,int x,int y)
{
  assert(app_layer(app));
  route_pointer(app,0,x,y,1);
  route_pointer(app,2,x,y,1);
}

static Uint8 player_bar_alpha(App *app)
{
  draw(app);
  SDL_Rect pixel={2,8,1,1};
  Uint32 rgba;
  assert(!SDL_RenderReadPixels(app->renderer,&pixel,SDL_PIXELFORMAT_RGBA8888,&rgba,4));
  return (Uint8)rgba;
}

static void check_player_alpha(App *app)
{
  SDL_Texture *rgba=SDL_CreateTexture(app->renderer,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_TARGET,
                                     app->viewport_w,app->height);
  assert(rgba && SDL_SetRenderTarget(app->renderer,rgba)==0);
  const RFTheme *saved=app->theme;
  for (int light=0;light<=1;light++) {
    app->theme=light ? &rf_cleanroom : &rf_after_hours;
    draw(app);
    int ys[]={8,app->height/2,app->height-8};
    for (size_t i=0;i<SDL_arraysize(ys);i++) {
      SDL_Rect pixel={2,ys[i],1,1};
      Uint32 rgba_pixel;
      assert(!SDL_RenderReadPixels(app->renderer,&pixel,SDL_PIXELFORMAT_RGBA8888,&rgba_pixel,4));
      if (i==1) assert(rgba_pixel==0);
      else assert(rgba_pixel>0 && rgba_pixel<255); /* translucent black, not opaque or theme-colored */
    }
  }
  advance_effects(app,SDL_GetTicks()); /* Finish presentation before testing chrome alone. */
  app->animate_feedback=1;
  Uint8 visible=player_bar_alpha(app);
  RFMediaSessionView current=player_view(app);
  Uint32 start=app->player.hide_at;
  player_tick(app,&current,start);
  advance_effects(app,start+100);
  Uint8 middle=player_bar_alpha(app);
  assert(middle>0 && middle<visible);
  player_tap(app,app->viewport_w/2,app->height/2);
  assert(player_bar_alpha(app)==middle); /* reverse without jumping */
  advance_effects(app,SDL_GetTicks()+250);
  assert(player_bar_alpha(app)==visible);
  start=app->player.hide_at;
  player_tick(app,&current,start);
  advance_effects(app,start+250);
  assert(player_bar_alpha(app)==0);
  player_tap(app,app->viewport_w/2,app->height/2);
  advance_effects(app,SDL_GetTicks()+100);
  middle=player_bar_alpha(app);
  assert(middle>0 && middle<visible);
  advance_effects(app,SDL_GetTicks()+250);
  assert(player_bar_alpha(app)==visible);
  app->animate_feedback=0;
  app->theme=saved;
  assert(!SDL_SetRenderTarget(app->renderer,NULL));
  SDL_DestroyTexture(rgba);
}

static void close_player(App *app)
{
  RFMediaSessionView v;
  rf_media_session_view(app->media_session,&v);
  if (v.state==RF_MEDIA_PLAYING) {
    player_tap(app,app->viewport_w-24,app->height-24);
    rf_media_host_pump(0);
  }
  player_tap(app,app->viewport_w-24,22);
  assert(!app_layer(app));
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
  assert(navigation_visible_url(app,url) && !strcmp(url,expected));
}

/* Uses the normal shared navigation and a fresh pane stack on a committed replica. */
// @relation(RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-021, scope=range_start, role=Test)
static void occurrence_round_trip(App *app,RFMediaDisk *disk)
{
  RFMediaStore *projector=NULL;
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  RFMediaChange reorder[2]={0};
  RFMediaRow moved[2];
  int64_t original_order[2];
  const RFMediaKey ids[]={{"rec","yte_first"},{"rec","yte_second"}};
  for (size_t i=0;i<SDL_arraysize(moved);i++) {
    assert(rf_media_store_get(projector,RF_MEDIA_OCCURRENCES,&ids[i],&moved[i])==RF_MEDIA_OK);
    original_order[i]=moved[i].ordinal;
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
  close_player(app);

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
  app->media_status.access=RF_ACCESS_REJECTED;
  assert(navigation_start(app,&route)==1);
  assert(shows(app,"Media unavailable"));
  assert(!shows(app,"Local video"));
  app->media_status.access=RF_ACCESS_CONFIRMED;
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  for (size_t i=0;i<SDL_arraysize(moved);i++) moved[i].ordinal=original_order[i];
  assert(rf_media_store_apply(projector,reorder,SDL_arraysize(reorder),NULL)==RF_MEDIA_OK);
  rf_media_store_close(projector);
}
// @relation(RF-SWT-MEDIA-HELM-006, RF-SWT-MEDIA-HELM-021, scope=range_end)

static void empty_playlist(App *app,RFMediaDisk *disk)
{
  RFMediaStore *projector=NULL;
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  RFMediaRow list={.key={"rec","ytp_empty"},.entry.label.title="Empty list",
    .playlist_kind=RF_MEDIA_PLAYLIST_ORDINARY,.refresh=RF_MEDIA_REFRESH_CURRENT};
  RFMediaChange change={.table=RF_MEDIA_PLAYLISTS,.key=list.key,.row=&list};
  assert(rf_media_store_apply(projector,&change,1,NULL)==RF_MEDIA_OK);
  rf_media_store_close(projector);
  assert(go(app,HOME));
  RFRoute route;
  assert(rf_route_parse("/rec/youtube/playlists/rec/ytp_empty",&route));
  assert(navigation_start(app,&route)==1);
  prepare_rows(app);
  View view=live_view(app);
  assert(!view.count && view.empty_icon==RF_ICON_VIDEO_SLASH);
  assert(view.empty_message && !strcmp(view.empty_message,"No Content"));
  app->slide=0;
  draw(app);
  assert(app->ui.empty_icons[RF_ICON_VIDEO_SLASH]);
  rf_ui_purge(&app->ui);
  assert(!app->ui.empty_icons[RF_ICON_VIDEO_SLASH]);
  assert(go(app,HOME));
}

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
  app->media_status.access=RF_ACCESS_REJECTED;
  choose(app,MV_ROW,0);
  assert(shows(app,"Remove unusable file from This Device"));
  app->media_status.access=RF_ACCESS_CONFIRMED;
  activate_control(app,ELEM_BACK);
  activate_control(app,ELEM_BACK);
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_NEWS);
  address(app,"/rec/news");
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_HISTORY);
  assert(shows(app,"Clear REC history"));
  activate_control(app,ELEM_BACK);
  choose(app,MV_ROUTE,LINK_REC_YOUTUBE);
  assert(shows(app,"Mixed playlist"));
  assert(shows(app,"2 playable"));
  assert(app->pane->media->n==1);
  assert(!shows(app,"Confirmed"));
  assert(!shows(app,"Refresh YouTube catalog"));
  MediaSyncInfo sync=media_sync_info(app);
  assert(!strcmp(sync.state,"Provider backoff"));
  assert(sync.reason && !strcmp(sync.reason,"Network failure"));
  assert(sync.next[0] && !sync.last[0]);
  app->media_status.access=RF_ACCESS_REJECTED;
  sync=media_sync_info(app);
  assert(!sync.next[0] && !sync.reason);
  app->media_status.access=RF_ACCESS_CONFIRMED;
  choose(app,MV_ROW,0);
  address(app,"/rec/youtube/playlists/rec/ytp_mix");
  choose(app,MV_ROW,2);
  address(app,"/rec/youtube/occurrences/rec/ytp_mix/yte_second");
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
  assert(shows(app,"REC job · Processing"));
  assert(shows(app,"ETA 18 s"));
  int depth=app->leaf;
  choose(app,MV_QUEUE,0);
  assert(app_layer(app) && app->leaf==depth);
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
  assert(app->media_surface.x==0 && app->media_surface.w==app->viewport_w);
  SDL_SetWindowSize(app->window,1024,600);
  layout(app,app->window);
  media_place_surface(app);
  assert(app->multi && app->width<app->viewport_w);
  assert(app->media_surface.x==0 && app->media_surface.w==1024);
  assert(app->media_surface.y==0 && app->media_surface.h==600);
  check_player_alpha(app);
  player_tap(app,72,24);
  rf_media_session_view(app->media_session,&current);
  assert(current.fill && !current.audio_only && current.index==1);
  player_tap(app,72,24);
  rf_media_session_view(app->media_session,&current);
  assert(!current.fill);
  draw(app);
  assert(app->ui.icons[RF_ICON_HEADPHONES] && app->ui.icons[RF_ICON_PAUSE]);
  player_tick(app,&current,app->player.hide_at);
  media_place_surface(app);
  assert(app->media_surface.y==0 && app->media_surface.h==app->height);
  player_tap(app,app->viewport_w/2,app->height/2);
  player_tap(app,24,22);
  rf_media_session_view(app->media_session,&current);
  assert(current.audio_only && current.index==1 && current.state==RF_MEDIA_PLAYING);
  media_place_surface(app);
  assert(!app->media_surface.visible);
  player_tap(app,24,22);
  media_place_surface(app);
  assert(app->media_surface.visible);
  SDL_SetWindowSize(app->window,360,600);
  layout(app,app->window);
  player_tap(app,app->viewport_w-24,22);
  assert(!app_layer(app));
  address(app,"/rec/youtube/occurrences/rec/ytp_mix/yte_second");
  media_place_surface(app);
  assert(!app->media_surface.visible);
  rf_media_session_view(app->media_session,&current);
  assert(current.index==1 && current.count==2);
  advance_effects(app,SDL_GetTicks());
  app->animate_feedback=1;
  activate_control(app,ELEM_MEDIA_NOW);
  address(app,"/rec/now-playing");
  Uint32 start=SDL_GetTicks();
  advance_effects(app,start);
  advance_effects(app,start+RF_PRESENT_MS/2);
  media_place_surface(app);
  assert(app->overlay.moving && app->media_surface.y==75 && app->media_surface.h==600);
  advance_effects(app,start+RF_PRESENT_MS);
  media_place_surface(app);
  assert(!app->overlay.moving && app->media_surface.y==0);
  player_tap(app,app->viewport_w-24,22);
  assert(app->overlay.moving && app_layer(app));
  start=app->overlay.start;
  advance_effects(app,start+RF_DISMISS_MS/2);
  media_place_surface(app);
  assert(app->media_surface.y==75 && app->media_surface.h==600);
  advance_effects(app,start+RF_DISMISS_MS);
  assert(!app_layer(app) && !app->media_surface.visible);
  app->animate_feedback=0;
  activate_control(app,ELEM_MEDIA_NOW);
  close_player(app);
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
  assert(!strcmp(event.basis,"1:0")); /* a newer projected epoch cannot rebase an existing play */
}
// @relation(RF-SWT-MEDIA-HELM-027, RF-SWT-MEDIA-HELM-029, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-023, scope=range_start, role=Test)
static void lost_copy_in_foreground(App *app,RFMediaDisk *disk,const char *dbpath)
{
  RFMediaRow row={0};
  RFMediaKey item={"rec","ytv_song"}, list={"rec","ytp_mix"};
  assert(rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&item,&row)==RF_MEDIA_OK);
  RFMediaCopy copy=row.entry.copy;
  RFMediaStore *journal=NULL;
  assert(rf_media_store_open(&journal,&app->store,disk)==RF_MEDIA_OK);
  RFMediaIntent i={.id="00000000-0000-4000-8000-000000000001",.order="00000000000000000001",
    .request={.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=item},.source=copy,.offset=4,.transfer=RF_MEDIA_JOB_COMPLETE};
  assert(rf_media_store_intent_put(journal,&i)==RF_MEDIA_OK);
  rf_media_store_close(journal);
  rf_media_disk_close(disk);
  RFNocProfile profile={0};
  assert(strlen(dbpath)<sizeof profile.db);
  strcpy(profile.db,dbpath);
  assert(rf_media_worker_open(&app->media_worker,&profile,"ui-fixture")==RF_MEDIA_OK);
  rf_media_worker_foreground(app->media_worker,0);
  for (int n=0;n<500 && !rf_media_worker_status(app->media_worker).device_ready;++n) SDL_Delay(10);
  assert(rf_media_worker_status(app->media_worker).device_ready);
  RFControls refresh={.find_id=ELEM_SYNC_YOUTUBE}, now={.find_id=ELEM_SYNC_NOW};
  app->media_status.access=RF_ACCESS_CONFIRMED;
  sync_dialog(app,&refresh);
  sync_dialog(app,&now);
  assert(refresh.result==ELEM_SYNC_YOUTUBE && now.result==ELEM_SYNC_NOW);
  assert(now.frame.y+now.frame.h<=refresh.frame.y && refresh.frame.y+refresh.frame.h<=app->height);
  app->media_status.access=RF_ACCESS_REJECTED;
  media_invalidate(app);
  refresh=(RFControls){.find_id=ELEM_SYNC_YOUTUBE};
  sync_dialog(app,&refresh);
  assert(!refresh.result && !app->youtube_sync.reason);
  app->media_status=rf_media_worker_status(app->media_worker);
  media_invalidate(app);
  RFMediaCopy obsolete=copy;
  strcpy(obsolete.revision,"rv_older");
  uint64_t revision=rf_media_worker_status(app->media_worker).revision;
  assert(rf_media_worker_local_failure(app->media_worker,&obsolete,RF_MEDIA_MISSING)==RF_MEDIA_PENDING);
  for (int n=0;n<500 && rf_media_worker_status(app->media_worker).revision==revision;++n) SDL_Delay(10);
  assert(rf_media_worker_status(app->media_worker).revision!=revision);

  RFMediaEntry *queue=NULL; size_t count=0;
  assert(rf_media_store_queue(app->media_store,&list,&queue,&count)==RF_MEDIA_OK && count==2);
  RFMediaLease pin={0};
  assert(rf_media_lease_acquire("ui-fixture",&copy,&pin)==RF_MEDIA_OK);
  assert(truncate(pin.path,1)==0);
  assert(rf_media_session_start(app->media_session,queue,count,1,0)==RF_MEDIA_OK);
  rf_media_store_queue_free(queue);
  rf_media_host_pump(0);
  RFMediaSessionView v={0};
  rf_media_session_view(app->media_session,&v);
  assert(v.state==RF_MEDIA_SESSION_FAILED && v.error==RF_MEDIA_CORRUPT && v.count==2 && v.index==1);
  assert(!strcmp(v.entry->occurrence.id,"yte_second"));
  for (int n=0;n<500;++n) {
    if (rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&item,&row)==RF_MEDIA_MISSING) break;
    SDL_Delay(10);
  }
  assert(rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&item,&row)==RF_MEDIA_MISSING);
  assert(rf_media_store_get(app->media_store,RF_MEDIA_PLAYLISTS,&list,&row)==RF_MEDIA_OK && !row.device_count);
  assert(access(pin.path,F_OK)==0);
  /* Even if a size-only check would pass again, the confirmed failure must
   * not resurrect the copy on foreground verification. */
  assert(truncate(pin.path,4)==0);
  rf_media_lease_release(&pin);
  rf_media_worker_foreground(app->media_worker,1);
  for (int n=0;n<500 && !rf_media_worker_status(app->media_worker).device_ready;++n) SDL_Delay(10);
  assert(rf_media_worker_status(app->media_worker).device_ready);
  assert(rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&item,&row)==RF_MEDIA_MISSING);
}
// @relation(RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-023, scope=range_end)

static void open_player_fixture(App *app,const RFMediaRow *row,const char *occurrence)
{
  assert(go(app,HOME));
  if (occurrence) {
    char path[128];
    int n=snprintf(path,sizeof path,"/rec/youtube/occurrences/rec/ytp_player/%s",occurrence);
    assert(n>0 && n<(int)sizeof path);
    RFRoute route;
    assert(rf_route_parse(path,&route) && navigation_start(app,&route)==1);
    choose(app,MV_QUEUE,0);
  } else {
    activate_control(app,ELEM_REC);
    choose(app,MV_ROUTE,LINK_REC_DOWNLOADS);
    choose(app,MV_TABLE,RF_MEDIA_DEVICE_COPIES);
    prepare_rows(app);
    RFMediaPane *v=app->pane->media;
    int i=0;
    for (;i<v->n;i++) {
      RFMediaLine *line=&v->lines[i];
      if (line->kind==MV_ROW && rf_media_ui_key_equal(&v->rows[line->source].key,&row->key)) break;
    }
    assert(i<v->n);
    activate_control(app,ELEM_ROWS+i);
    choose(app,MV_PLAY,0);
  }
  address(app,"/rec/now-playing");
}

static void check_player_fixture(App *app,const RFMediaRow *row,const char *occurrence,RFMediaResult error)
{
  RFMediaSession *session=app->media_session;
  open_player_fixture(app,row,occurrence);
  assert(app->media_session==session);
  RFMediaSessionView v;
  rf_media_session_view(session,&v);
  assert(v.state==RF_MEDIA_LOADING && v.entry && v.count==(occurrence ? 2u : 1u));
  assert(!strcmp(v.entry->occurrence.id,occurrence ? occurrence : ""));
  assert(rf_media_ui_key_equal(&v.entry->label.item,&row->key));
  const RFMediaCopy *copy=&v.entry->copy, *expected=&row->entry.copy;
  assert(rf_media_ui_key_equal(&copy->item,&expected->item));
  assert(rf_media_ui_key_equal(&copy->representation,&expected->representation));
  assert(!strcmp(copy->revision,expected->revision) && !strcmp(copy->mime,expected->mime));
  assert(copy->bytes==expected->bytes);
  rf_media_host_pump(0); /* lease + ready or exact-copy failure */
  rf_media_host_pump(0); /* acknowledge Play, if admitted */
  rf_media_session_view(session,&v);
  if (error!=RF_MEDIA_OK) {
    assert(v.state==RF_MEDIA_SESSION_FAILED && v.error==error && !v.can_seek);
  } else {
    assert(v.state==RF_MEDIA_PLAYING && v.error==RF_MEDIA_OK);
    player_tap(app,app->viewport_w-24,app->height-24);
    rf_media_host_pump(0);
    rf_media_session_view(session,&v);
    assert(v.state==RF_MEDIA_SESSION_PAUSED);
    player_tap(app,app->viewport_w-24,app->height-24);
    rf_media_host_pump(0);
    rf_media_host_pump(100);
    rf_media_session_view(session,&v);
    assert(v.state==RF_MEDIA_PLAYING && v.position_ms==100);
  }
  close_player(app);
  rf_media_session_view(session,&v);
  assert(v.state==RF_MEDIA_IDLE && !v.entry);
}

static void publish_fixture(RFMediaDisk *disk,RFMediaCopy *copy,const char *path)
{
  FILE *f=fopen(path,"rb");
  assert(f);
  unsigned char bytes[16384];
  size_t n=fread(bytes,1,sizeof bytes,f);
  assert(n>0 && n<sizeof bytes && feof(f) && !ferror(f));
  assert(!fclose(f));
  copy->bytes=n;
  assert(rf_media_disk_write(disk,copy,0,bytes,n)==RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk,copy)==RF_MEDIA_OK);
}

// @relation(RF-SWT-MEDIA-HELM-015, scope=range_start, role=Test)
static void reusable_player(App *app,RFMediaDisk *disk,const char *audio,const char *av)
{
  RFMediaStore *projector=NULL;
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  RFMediaRow playlist={.key={"rec","ytp_player"},.entry.label.title="Player fixtures",.entry_count=2};
  RFMediaRow copies[]={
    {.key={"rec","ytv_player_audio"},.entry.label.title="Standalone audio",
     .entry.copy={.representation={"rec","rcf_audio"},.revision="rv_pcm",.mime="audio/wav"}},
    {.key={"rec","ytv_player_video"},.entry.label.title="Audiovisual sample",
     .entry.copy={.representation={"rec","rcf_av"},.revision="rv_av",.mime="video/mp4"}},
  };
  RFMediaRow members[]={
    {.key={"rec","yte_player_audio"}},
    {.key={"rec","yte_player_video"},.ordinal=1},
  };
  RFMediaChange catalog[5]={{.table=RF_MEDIA_PLAYLISTS,.key=playlist.key,.row=&playlist}};
  RFMediaRow items[SDL_arraysize(copies)]={0};
  RFMediaChange local[SDL_arraysize(copies)];
  for (size_t i=0;i<SDL_arraysize(copies);i++) {
    RFMediaRow *row=&copies[i];
    row->device_playable=1;
    row->entry.label.item=row->entry.copy.item=row->key;
    publish_fixture(disk,&row->entry.copy,i==0 ? audio : av);
    members[i].playlist=playlist.key;
    members[i].entry.label=row->entry.label;
    members[i].entry.occurrence=members[i].key;
    catalog[1+i]=(RFMediaChange){.table=RF_MEDIA_OCCURRENCES,.key=members[i].key,.row=&members[i]};
    items[i]=(RFMediaRow){.key=row->key,.entry.label=row->entry.label};
    catalog[3+i]=(RFMediaChange){.table=RF_MEDIA_ITEMS,.key=row->key,.row=&items[i]};
    local[i]=(RFMediaChange){.table=RF_MEDIA_DEVICE_COPIES,.key=row->key,.row=row};
  }
  assert(rf_media_store_apply(projector,catalog,SDL_arraysize(catalog),NULL)==RF_MEDIA_OK);
  assert(rf_media_store_apply(projector,local,SDL_arraysize(local),NULL)==RF_MEDIA_OK);
  for (size_t i=0;i<SDL_arraysize(copies);i++) {
    check_player_fixture(app,&copies[i],members[i].key.id,RF_MEDIA_OK);
    check_player_fixture(app,&copies[i],NULL,RF_MEDIA_OK);
  }
  /* Leave stale replica rows: both entry points must recheck the exact lease,
   * not trust a playable badge or fall back to a different revision/stream. */
  RFMediaCopy *audio_copy=&copies[0].entry.copy;
  RFMediaCopy alternate=*audio_copy;
  strcpy(alternate.revision,"rv_other");
  publish_fixture(disk,&alternate,audio);
  assert(rf_media_disk_remove(disk,audio_copy)==RF_MEDIA_OK);
  RFMediaLease pin={0};
  assert(rf_media_lease_acquire("ui-fixture",&copies[1].entry.copy,&pin)==RF_MEDIA_OK);
  assert(truncate(pin.path,1)==0);
  rf_media_lease_release(&pin);
  for (size_t i=0;i<SDL_arraysize(copies);i++) {
    RFMediaResult error=i==0 ? RF_MEDIA_MISSING : RF_MEDIA_CORRUPT;
    check_player_fixture(app,&copies[i],members[i].key.id,error);
    check_player_fixture(app,&copies[i],NULL,error);
  }
  assert(rf_media_disk_write(disk,audio_copy,0,"partial",7)==RF_MEDIA_OK);
  check_player_fixture(app,&copies[0],members[0].key.id,RF_MEDIA_MISSING);
  check_player_fixture(app,&copies[0],NULL,RF_MEDIA_MISSING);
  assert(rf_media_disk_discard(disk,audio_copy)==RF_MEDIA_OK);
  assert(rf_media_disk_remove(disk,&alternate)==RF_MEDIA_OK);
  assert(rf_media_disk_remove(disk,&copies[1].entry.copy)==RF_MEDIA_OK);
  publish_fixture(disk,audio_copy,audio);
  publish_fixture(disk,&copies[1].entry.copy,av);
  for (size_t i=0;i<SDL_arraysize(catalog);i++) {
    catalog[i].row=NULL;
    catalog[i].remove=1;
  }
  assert(rf_media_store_apply(projector,catalog,SDL_arraysize(catalog),NULL)==RF_MEDIA_OK);
  rf_media_store_close(projector);
  RFMediaEntry *queue=NULL;
  size_t count=0;
  assert(rf_media_store_queue(app->media_store,&playlist.key,&queue,&count)==RF_MEDIA_EMPTY);
  assert(!queue && !count);
  for (size_t i=0;i<SDL_arraysize(copies);i++) check_player_fixture(app,&copies[i],NULL,RF_MEDIA_OK);
  puts("PASS: playlist and Downloads share playback and exact local-copy admission");
}
// @relation(RF-SWT-MEDIA-HELM-015, scope=range_end)

int main(int argc,char **argv)
{
  assert(argc==3);
  /* Runner must explicitly supply a disposable native storage root. */
  const char *state=getenv("XDG_STATE_HOME");
  assert(getenv("RF_MEDIA_TEST_STORAGE") && state);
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
  char dbpath[1024];
  assert(snprintf(dbpath,sizeof dbpath,"%s/cache.sqlite",state)<(int)sizeof dbpath);
  assert(mkdir(state,0700)==0);
  assert(rf_store_open(&app->store,dbpath)==SQLITE_OK);
  assert(rf_media_disk_open(&disk,"ui-fixture")==RF_MEDIA_OK);
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  fixture(projector,disk);
  capture_live_view_basis(projector);
  rf_media_store_close(projector);
  assert(rf_media_store_open(&app->media_store,&app->store,NULL)==RF_MEDIA_OK);
  assert(rf_media_host_mount("ui-fixture")==RF_MEDIA_OK);
  app->media_mounted=1;
  assert(rf_media_session_open(&app->media_session,media_observe,app)==RF_MEDIA_OK);
  rf_media_session_local_failure(app->media_session,media_local_failure);
  navigate_and_play(app);
  occurrence_round_trip(app,disk);
  empty_playlist(app,disk);
  reusable_player(app,disk,argv[1],argv[2]);
  lost_copy_in_foreground(app,disk,dbpath);
  media_stop(app);
  int drained=0;
  for (int n=0;n<500 && !(drained=media_drain(app));++n) SDL_Delay(10);
  assert(drained);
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
