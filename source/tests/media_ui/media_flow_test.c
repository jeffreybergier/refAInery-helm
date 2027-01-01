#define SDL_MAIN_HANDLED
#define RF_NOC_CLIENT 1
#define RF_HELM_MEDIA 1
#include <assert.h>
#include <unistd.h>
#include <sys/stat.h>
#include "media_session.h"
#include "media_worker.h"
#include "../../shared/text.h"

static RFMediaResult reject_fast_rate;
static RFMediaResult fixture_command(RFMediaSession *session,const RFMediaCommand *command)
{
  if (reject_fast_rate && command->kind==RF_MEDIA_RATE && command->rate>2.) return reject_fast_rate;
  return rf_media_session_command(session,command);
}

static _Alignas(max_align_t) int art_requests;
static RFMediaResult fixture_artwork(RFMediaWorker *worker,const RFMediaKey *key)
{
  if (worker!=(RFMediaWorker *)&art_requests) return rf_media_worker_artwork(worker,key);
  ++art_requests;
  return RF_MEDIA_PENDING;
}
#define rf_media_worker_artwork fixture_artwork
static int video_measures;
static int measure_video_text(const char *,int,int);
#define rf_text_measure measure_video_text
#define rf_media_session_command fixture_command
#define main helm_main
#include "../../native/media_storage.h"
#include "../../shared/main.c"
#undef main
#undef rf_media_session_command
#undef rf_media_worker_artwork
#undef rf_text_measure

static void artwork_pressure(App *app)
{
  const int slots=(int)SDL_arraysize(app->media_art);
  app->media_worker=(RFMediaWorker *)&art_requests;
  app->media_status.access=RF_ACCESS_CONFIRMED;
  for (int frame=0;frame<4;frame++) {
    ++app->frame;
    for (int i=0;i<slots+3;i++) {
      RFMediaKey key={.scope="rec"};
      snprintf(key.id,sizeof key.id,"rca_%d",i);
      media_art_request(app,&key);
    }
    /* Complete admitted work; a repeat traversal must not evict those rows. */
    for (int i=0;i<slots;i++) app->media_art[i].pending=0;
    assert(art_requests==slots);
  }
  ++app->frame;
  media_art_request(app,&(RFMediaKey){"rec","rca_new"});
  assert(art_requests==slots+1); /* A changed viewport can reuse an old slot. */
  media_forget_art(app);
  app->media_worker=NULL;
  app->media_status=(RFMediaWorkerStatus){0};
}

static int measure_video_text(const char *text,int size,int face)
{
  ++video_measures;
  return rf_text_measure(text,size,face);
}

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

static void check_now_playing_icon(App *app,RFIcon expected)
{
  assert(app->media_recent);
  SDL_Color accent=app->theme->brass;
  for (int hover=0;hover<=1;hover++) {
    /* Reset the cached tint so a previous player draw cannot satisfy this check. */
    if (app->ui.icons[expected]) SDL_SetTextureColorMod(app->ui.icons[expected],0,0,0);
    RFControls pass={.paint=&app->ui,.hover=hover ? ELEM_MEDIA_NOW : 0};
    header_button(app,&pass,1,ELEM_MEDIA_NOW,"Now Playing");
    Uint8 r,g,b;
    assert(app->ui.icons[expected] && !SDL_GetTextureColorMod(app->ui.icons[expected],&r,&g,&b));
    assert(r==accent.r && g==accent.g && b==accent.b);
  }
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

static void tap_player_control(App *app,int id);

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
  assert(shows(app,"REC job · Processing"));
  assert(shows(app,"ETA 18 s"));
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

static void playlist_window(App *app,RFMediaDisk *disk)
{
  RFMediaStore *writer=NULL;
  assert(rf_media_store_open(&writer,&app->store,disk)==RF_MEDIA_OK);
  RFMediaRow list={.key={"rec","ytp_long"},.refresh=RF_MEDIA_REFRESH_CURRENT,.entry_count=120};
  RFMediaRow item={.key={"rec","ytv_new"},.entry.label={.title="A title",.channel="Channel"},
    .actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_DOWNLOAD)};
  item.entry.label.item=item.key;
  RFMediaChange catalog[]={{RF_MEDIA_PLAYLISTS,list.key,0,&list},{RF_MEDIA_ITEMS,item.key,0,&item}};
  assert(rf_media_store_apply(writer,catalog,2,NULL)==RF_MEDIA_OK);
  RFMediaRow member={.playlist=list.key,.key.scope="rec",.entry.label.item=item.key};
  for (int i=0;i<120;i++) {
    snprintf(member.key.id,sizeof member.key.id,"yte_long%d",i);
    member.ordinal=i;
    RFMediaChange add={RF_MEDIA_OCCURRENCES,member.key,0,&member};
    assert(rf_media_store_apply(writer,&add,1,NULL)==RF_MEDIA_OK);
  }
  assert(go(app,HOME));
  RFRoute route;
  assert(rf_route_parse("/rec/youtube/playlists/rec/ytp_long",&route) && navigation_start(app,&route)==1);
  app->slide=0;
  prepare_rows(app);
  Pane *p=app->pane;
  assert(p->count==120 && p->media->n==0 && p->media->loaded<120);
  p->lv.pos=114*row_height(app);
  prepare_rows(app);
  draw(app);
  assert(app->ui.icons[RF_ICON_CLOUD_ARROW_DOWN]);
  SDL_Rect row_box={0,0,320,pane_row_height(p)};
  video_draw(app,p->media,119,row_box,RF_STATE_NORMAL);
  ++app->media_status.revision;
  prepare_rows(app);
  video_measures=0;
  video_draw(app,p->media,119,row_box,RF_STATE_NORMAL);
  assert(!video_measures); /* A job/progress refresh doesn't change title layout. */
  strcpy(item.entry.label.title,"A changed title with more words");
  assert(rf_media_store_apply(writer,catalog+1,1,NULL)==RF_MEDIA_OK);
  ++app->media_status.revision;
  prepare_rows(app);
  video_draw(app,p->media,119,row_box,RF_STATE_NORMAL);
  assert(video_measures && !strcmp(p->media->videos[119-p->media->first].label.title,item.entry.label.title));
  video_measures=0;
  ++row_box.w;
  video_draw(app,p->media,119,row_box,RF_STATE_NORMAL);
  assert(video_measures);
  int depth=app->leaf;
  activate_control(app,ELEM_ROWS+119);
  assert(app->leaf==depth && pane_layer(p)==PRESENT_VIDEO && !app->media_ticket);
  assert(!strcmp(p->media->target.occurrence.id,"yte_long119"));
  RFControls confirm={.find_id=ELEM_VIDEO_CONFIRM};
  assert(query_controls(app,&confirm) && confirm.result==ELEM_VIDEO_CONFIRM);
  RFMediaRequest request;
  assert(video_request(&p->media->target,RF_ACCESS_CONFIRMED,0,&request));
  assert(request.action==RF_MEDIA_DEVICE_DOWNLOAD && rf_media_ui_key_equal(&request.key,&item.key));
  assert(!video_request(&p->media->target,RF_ACCESS_REJECTED,0,&request));
  layer_key(app,SDLK_ESCAPE);
  assert(!pane_layer(p) && !app->media_ticket);
  RFMediaRow job={.key={"rec","rcj_problem"},.state=RF_MEDIA_JOB_FAILED,.entry.label.item=item.key,
    .job_failure=RF_MEDIA_JOB_NO_SPACE,.actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_RETRY)};
  RFMediaChange change={RF_MEDIA_REC_JOBS,job.key,0,&job};
  assert(rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK);
  media_invalidate(app);
  prepare_rows(app);
  draw(app);
  assert(app->ui.icons[RF_ICON_WARNING]);
  activate_control(app,ELEM_ROWS+119);
  RFControls remove={.find_id=ELEM_VIDEO_DELETE};
  assert(query_controls(app,&remove) && remove.result==ELEM_VIDEO_DELETE);
  assert(video_request(&p->media->target,RF_ACCESS_CONFIRMED,0,&request));
  assert(request.action==RF_MEDIA_DEVICE_DOWNLOAD && !strcmp(request.retry_rec,"rcj_problem"));
  draw(app);
  activate_control(app,ELEM_VIDEO_DELETE);
  prepare_rows(app);
  assert(!pane_layer(p) && !app->media_ticket);
  activate_control(app,ELEM_ROWS+119);
  assert(rf_video_state(&p->media->target)==VIDEO_MISSING);
  assert(rf_media_store_get(writer,RF_MEDIA_REC_JOBS,&job.key,&job)==RF_MEDIA_OK && job.state==RF_MEDIA_JOB_FAILED);
  assert(rf_video_state(&p->media->videos[118-p->media->first])==VIDEO_MISSING); /* Same acknowledged job. */
  layer_key(app,SDLK_ESCAPE);
  ++job.activity_ms;
  assert(rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK);
  media_invalidate(app);
  prepare_rows(app);
  assert(rf_video_state(&p->media->videos[118-p->media->first])==VIDEO_FAILED);
  activate_control(app,ELEM_ROWS+119);
  ++job.activity_ms;
  assert(rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK);
  activate_control(app,ELEM_VIDEO_DELETE); /* May not dismiss a failure newer than the dialog. */
  assert(p->notice && strstr(p->notice,"changed"));
  prepare_rows(app);
  assert(rf_video_state(&p->media->videos[118-p->media->first])==VIDEO_FAILED);
  activate_control(app,ELEM_ROWS+119);
  assert(pane_layer(p)==PRESENT_VIDEO);
  RFMediaChange move={RF_MEDIA_OCCURRENCES,member.key,0,&member};
  member.ordinal=0;
  assert(rf_media_store_apply(writer,&move,1,NULL)==RF_MEDIA_OK);
  activate_control(app,ELEM_VIDEO_DELETE); /* The same item and job at a new rank aren't the same occurrence. */
  assert(p->notice && strstr(p->notice,"Playlist or download changed"));
  member.ordinal=119;
  assert(rf_media_store_apply(writer,&move,1,NULL)==RF_MEDIA_OK);
  prepare_rows(app);
  activate_control(app,ELEM_ROWS+119);
  assert(pane_layer(p)==PRESENT_VIDEO && rf_video_state(&p->media->target)==VIDEO_FAILED);
  RFMediaChange drop={RF_MEDIA_OCCURRENCES,member.key,1,NULL};
  assert(rf_media_store_apply(writer,&drop,1,NULL)==RF_MEDIA_OK);
  activate_control(app,ELEM_VIDEO_CONFIRM);
  assert(!pane_layer(p) && !app->media_ticket && p->notice && strstr(p->notice,"changed"));
  RFMediaRow local={.key={"device","00000000-0000-4000-8000-000000000123"},.state=RF_MEDIA_JOB_FAILED,
    .error=RF_MEDIA_SPACE,.entry.label.item=item.key,
    .actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_RETRY)|RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_CANCEL)};
  change.remove=1;
  RFMediaChange jobs[]={change,{RF_MEDIA_DEVICE_JOBS,local.key,0,&local}};
  assert(rf_media_store_apply(writer,jobs,2,NULL)==RF_MEDIA_OK);
  prepare_rows(app);
  activate_control(app,ELEM_ROWS+118);
  assert(pane_layer(p)==PRESENT_VIDEO && rf_video_state(&p->media->target)==VIDEO_FAILED);
  assert(video_request(&p->media->target,RF_ACCESS_CONFIRMED,1,&request));
  assert(request.action==RF_MEDIA_DEVICE_CANCEL && rf_media_ui_key_equal(&request.key,&local.key));
  assert(video_request(&p->media->target,RF_ACCESS_CONFIRMED,0,&request));
  assert(request.action==RF_MEDIA_DEVICE_RETRY && rf_media_ui_key_equal(&request.key,&local.key));
  layer_key(app,SDLK_ESCAPE);
  local.state=RF_MEDIA_JOB_QUEUED;
  local.error=RF_MEDIA_OK;
  assert(rf_media_store_apply(writer,&jobs[1],1,NULL)==RF_MEDIA_OK);
  media_invalidate(app);
  prepare_rows(app);
  draw(app);
  assert(app->video_spinner && app->ui.progress_circle);
  rf_ui_purge(&app->ui);
  assert(!app->ui.progress_circle);
  activate_control(app,ELEM_ROWS+118);
  assert(pane_layer(p)==PRESENT_VIDEO && video_request(&p->media->target,RF_ACCESS_CONFIRMED,0,&request));
  assert(request.action==RF_MEDIA_DEVICE_CANCEL && rf_media_ui_key_equal(&request.key,&local.key));
  layer_key(app,SDLK_ESCAPE);
  jobs[1].remove=1;
  assert(rf_media_store_apply(writer,&jobs[1],1,NULL)==RF_MEDIA_OK);
  rf_media_store_close(writer);
  assert(go(app,HOME));
}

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
  prepare_rows(app);
  assert(!strcmp(app->pane->title,"REC") && app->pane->media->n==4);
  const char *root[]={"News","Podcasts","YouTube","Storage"};
  for (int i=0;i<4;++i) assert(!strcmp(app->pane->media->lines[i].title,root[i]));
  assert(rf_media_store_playable_count(app->media_store)==1); /* Two occurrences, one copy. */
  assert(app->pane->media->badges[2]==1);
  choose(app,MV_ROUTE,LINK_REC_DOWNLOADS);
  prepare_rows(app);
  assert(shows(app,"THIS DEVICE") && shows(app,"REC SERVER") && !shows(app,"REC jobs"));
  app->media_status.storage=(RFStorageReport){.local=1,.bytes={[RF_STORAGE_NEWS]=123,[RF_STORAGE_VIDEO]=4096}};
  media_invalidate(app); prepare_rows(app);
  assert(app->pane->media->lines[1].kind==MV_INFO && app->pane->media->lines[3].kind==MV_PURGE);
  choose(app,MV_PURGE,RF_STORAGE_VIDEO);
  assert(app->pane->rec.confirm==RF_STORAGE_VIDEO);
  activate_control(app,ELEM_VIDEO_DISMISS);
  assert(!app->pane->rec.confirm);
  assert(media_open(app,LINK_REC_DOWNLOADS,NULL,RF_MEDIA_DEVICE_JOBS,NULL,NULL));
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
  assert(!shows(app,"History") && !shows(app,"Now Playing"));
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
  prepare_rows(app);
  assert(app->pane->count==2 && !shows(app,"Download confirmed playlist"));
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  assert(!current.entry);
  int depth=app->leaf;
  activate_control(app,ELEM_ROWS+1);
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
  address(app,"/rec/youtube/playlists/rec/ytp_mix");
  media_place_surface(app);
  assert(!app->media_surface.visible);
  rf_media_session_view(app->media_session,&current);
  assert(current.index==1 && current.count==2);
  app->media_next_poll=SDL_GetTicks(); media_update(app);
  check_now_playing_icon(app,RF_ICON_PLAY);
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
  assert(current.entry && current.index==1 && current.count==2 && current.state==RF_MEDIA_SESSION_PAUSED);
  assert(current.recent_until && media_recent(&current,current.recent_until-1));
  assert(!media_recent(&current,current.recent_until));
  assert(current.recent_until-time(NULL)<=3600 && current.recent_until-time(NULL)>3590);
  app->media_next_poll=SDL_GetTicks(); media_update(app);
  check_now_playing_icon(app,RF_ICON_PAUSE);
  RFControls rate={.find_id=ELEM_PLAYER_RATE};
  activate_control(app,ELEM_MEDIA_NOW);
  player_controls(app,&rate);
  assert(rate.result==ELEM_PLAYER_RATE);
  assert(rate.frame.y==player_track(app).y && rate.frame.x+rate.frame.w==app->viewport_w-PLAYER_BAR);
  player_tap(app,rate.frame.x+20,rate.frame.y+20);
  assert(app->player.rate_open && player_view(app).rate==1.);
  tap_player_control(app,ELEM_PLAYER_RATE_OPTION+3);
  rf_media_host_pump(0);
  RFMediaSessionView after=player_view(app);
  assert(after.rate==1.25 && after.state==RF_MEDIA_SESSION_PAUSED && after.recent_until==current.recent_until);
  close_player(app);
  assert(rf_media_session_command(app->media_session,&(RFMediaCommand){.kind=RF_MEDIA_STOP})==RF_MEDIA_OK);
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
  /* Action zero was a durable provider refresh in older clients. */
  RFMediaIntent retired={.id="00000000-0000-4000-8000-000000000002",.order="00000000000000000002"};
  assert(!rf_media_accepts(RF_ACCESS_CONFIRMED,retired.request.action));
  assert(rf_media_store_intent_put(journal,&retired)==RF_MEDIA_OK);
  rf_media_store_close(journal);
  rf_media_disk_close(disk);
  RFNocProfile profile={0};
  assert(strlen(dbpath)<sizeof profile.db);
  strcpy(profile.db,dbpath);
  assert(rf_media_worker_open(&app->media_worker,&profile,"ui-fixture")==RF_MEDIA_OK);
  rf_media_worker_foreground(app->media_worker,0);
  for (int n=0;n<500 && !rf_media_worker_status(app->media_worker).device_ready;++n) SDL_Delay(10);
  assert(rf_media_worker_status(app->media_worker).device_ready);
  assert(!rf_media_worker_status(app->media_worker).queued); /* No replay of retired refresh. */
  RFSyncStatus saved=app->sync;
  app->sync=(RFSyncStatus){0};
  app->sync.floor.state=app->sync.mess.state=app->sync.mail.state=app->sync.rec.state=RF_CURRENT;
  app->media_status=(RFMediaWorkerStatus){.connection=RF_MEDIA_STALE_REMOTE,.error=RF_MEDIA_DENIED};
  assert(sync_health(app).level==RF_SYNC_WARN);
  assert(!strcmp(sync_health(app).summary,"Media storage denied"));
  assert(!strstr(media_connection(app),"Offline"));
  app->media_status=rf_media_worker_status(app->media_worker);
  app->media_status.connection=RF_MEDIA_CURRENT;
  app->media_status.access=RF_ACCESS_CONFIRMED;
  media_invalidate(app);
  assert(sync_health(app).level==RF_SYNC_WARN); /* provider backoff */
  app->youtube_sync.level=RF_SYNC_OK;
  assert(sync_health(app).level==RF_SYNC_OK);
  app->media_status.artwork=(RFArtworkCounts){.cached=10,.pending=3};
  assert(sync_health(app).level==RF_SYNC_BUSY);
  app->media_status.artwork.deferred=1;
  assert(sync_health(app).level==RF_SYNC_WARN);
  app->media_status.artwork=(RFArtworkCounts){.cached=10};
  assert(sync_health(app).level==RF_SYNC_OK);
  app->media_status.device_ready=0;
  assert(sync_health(app).level==RF_SYNC_BUSY);
  app->media_status.device_error=RF_MEDIA_IO;
  assert(sync_health(app).level==RF_SYNC_WARN);
  app->media_status=rf_media_worker_status(app->media_worker);
  app->sync=saved;
  media_invalidate(app);
  app->media_status.access=RF_ACCESS_CONFIRMED;
  RFControls done={.find_id=ELEM_SYNC_CLOSE};
  sync_dialog(app,&done);
  assert(done.result==ELEM_SYNC_CLOSE);
  int overflow=app->sync_overflow;
  RFControls idle={.find_id=ELEM_SYNC_OUTBOX};
  sync_dialog(app,&idle);
  app->sync.backfilling=app->sync.hydrating=app->sync.rec_hydrating=1;
  app->media_status.queued=5;
  app->media_status.artwork.deferred=2;
  RFControls busy={.find_id=ELEM_SYNC_CLOSE};
  sync_dialog(app,&busy);
  assert(SDL_RectEquals(&done.frame,&busy.frame) && overflow==app->sync_overflow);
  RFControls outbox={.find_id=ELEM_SYNC_OUTBOX};
  sync_dialog(app,&outbox);
  assert(outbox.result && SDL_RectEquals(&idle.frame,&outbox.frame));
  sync_toggle(app,outbox.result,outbox.frame);
  sync_dialog(app,&busy);
  assert(app->sync_overflow==overflow+3*SYNC_ROW && SDL_RectEquals(&done.frame,&busy.frame));
  sync_toggle(app,outbox.result,outbox.frame);
  app->sync=saved;
  app->media_status.access=RF_ACCESS_REJECTED;
  media_invalidate(app);
  sync_dialog(app,&done);
  assert(!app->youtube_sync.reason);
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
    assert(media_open(app,LINK_REC_VIDEO,&row->key,RF_MEDIA_ITEMS,NULL,NULL));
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
  assert(v.entry && v.state==(error==RF_MEDIA_OK ? RF_MEDIA_SESSION_PAUSED : RF_MEDIA_SESSION_FAILED));
  assert(rf_media_session_command(session,&(RFMediaCommand){.kind=RF_MEDIA_STOP})==RF_MEDIA_OK);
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
  puts("PASS: playlist and video details share playback and exact local-copy admission");
}
// @relation(RF-SWT-MEDIA-HELM-015, scope=range_end)

static RFMediaResult speed_fixture_prepare(void *context,const RFMediaEntry *entry,RFMediaCopy *copy,int request)
{
  (void)context; (void)request;
  *copy=entry->copy;
  return RF_MEDIA_OK;
}

static void tap_player_control(App *app,int id)
{
  RFControls hit={.find_id=id};
  player_controls(app,&hit);
  assert(hit.result==id);
  player_tap(app,hit.frame.x+hit.frame.w/2,hit.frame.y+hit.frame.h/2);
}

/* The fixture delivers a real adapter acknowledgement on demand. Keep the
 * periodic maintenance deadline in the future: only SDL dispatch can make
 * the settled UI pick up the new state on this turn. */
static void player_acknowledgement(App *app,RFMediaPlayback state,double rate)
{
  int networked=app->networked;
  app->networked=0; /* The player has no connected NOC in this fixture. */
  Uint32 maintenance=SDL_GetTicks()+60000;
  app->media_next_poll=maintenance;
  app->dirty=0;
  SDL_FlushEvents(SDL_FIRSTEVENT,SDL_LASTEVENT);
  rf_media_host_pump(0);
  if (state==RF_MEDIA_PLAYING) rf_media_host_pump(1); /* Coalesce STARTED and POSITION. */
  SDL_Event event;
  assert(SDL_WaitEventTimeout(&event,0)==1 && event.type==app->media_wake_event);
  assert(!SDL_HasEvent(app->media_wake_event));
  assert(input(app,app->window,&event));
  assert(advance(app,0)==1);
  assert(app->media_state==state && app->media_rate==rate);
  assert(app->media_next_poll==maintenance);
  assert(render_frame(app,NULL)==0);
  assert(advance(app,0)==0);
  app->networked=networked;
}

static void podcast_speed_button(App *app,RFMediaDisk *disk,const char *audio)
{
  RFMediaSession *session=app->media_session;
  RFMediaEntry entry={.label.item={"podcast","speed"},.copy={.item={"podcast","speed"},
    .representation={"podcast-file","speed"},.revision="rv_speed",.mime="audio/wav"},.duration_ms=500};
  publish_fixture(disk,&entry.copy,audio);
  int rec_absent=app->sync.rec_absent;
  app->sync.rec_absent=1; /* Transport fixture, no REC service/outbox. */
  rf_media_session_podcast(session,&(RFMediaPodcastOps){.prepare=speed_fixture_prepare,
    .lookup=media_podcast_lookup,.pin=media_podcast_pin});
  assert(rf_media_session_podcast_start(session,&entry)==RF_MEDIA_OK);
  rf_media_host_pump(0);
  rf_media_host_pump(0);
  assert(go(app,HOME));
  assert(media_open(app,LINK_REC_NOW,NULL,RF_MEDIA_ITEMS,NULL,NULL));
  assert(app_layer(app)==PRESENT_PLAYER && app->leaf==HOME);
  address(app,"/rec/now-playing");

  /* The video idle timeout must not fade or disable podcast controls. */
  app->media_next_poll=app->media_last_pump=SDL_GetTicks();
  media_update(app);
  RFMediaSessionView view=player_view(app);
  assert(view.podcast && view.state==RF_MEDIA_PLAYING);
  advance_effects(app,SDL_GetTicks()); /* Settle presentation before advancing the idle clock. */
  app->animate_feedback=1;
  Uint32 idle=app->player.hide_at;
  player_tick(app,&view,idle);
  advance_effects(app,idle+PLAYER_FADE_MS);
  const int controls[]={ELEM_PLAYER_RATE,ELEM_PLAYER_TOGGLE,ELEM_PLAYER_DONE};
  for (size_t i=0;i<SDL_arraysize(controls);++i) {
    RFControls hit={.find_id=controls[i]};
    player_controls(app,&hit);
    assert(hit.result==controls[i]);
  }
  SDL_Texture *rgba=SDL_CreateTexture(app->renderer,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_TARGET,
                                     app->viewport_w,app->height);
  assert(rgba && !SDL_SetRenderTarget(app->renderer,rgba));
  assert(player_bar_alpha(app)==app->theme->plate.a);
  assert(!SDL_SetRenderTarget(app->renderer,NULL));
  SDL_DestroyTexture(rgba);
  app->animate_feedback=0;

  tap_player_control(app,ELEM_PLAYER_TOGGLE);
  player_acknowledgement(app,RF_MEDIA_SESSION_PAUSED,1.);
  tap_player_control(app,ELEM_PLAYER_TOGGLE);
  player_acknowledgement(app,RF_MEDIA_PLAYING,1.);
  tap_player_control(app,ELEM_PLAYER_TOGGLE);
  player_acknowledgement(app,RF_MEDIA_SESSION_PAUSED,1.);
  player_tap(app,app->viewport_w-24,22);
  assert(!app_layer(app));
  app->media_next_poll=SDL_GetTicks();
  media_update(app);
  rf_media_session_view(session,&view);
  assert(view.podcast && view.state==RF_MEDIA_SESSION_PAUSED);
  check_now_playing_icon(app,RF_ICON_PAUSE);
  const RFMediaEntry *same_entry=view.entry;
  for (int i=0;i<3;++i) {
    const int modules[]={ELEM_MESS,ELEM_FLOOR,ELEM_REC};
    if (app->leaf!=HOME) assert(go(app,HOME));
    activate_control(app,modules[i]);
    int depth=app->leaf;
    assert(depth>HOME && list_top(app)==NAV_BAR_H);
    RFControls hit={.find_id=ELEM_MEDIA_NOW},sync={.find_id=ELEM_SYNC},theme={.find_id=ELEM_FINISH};
    screen_controls(app,&hit,app->pane->screen,app->pane->module,1);
    screen_controls(app,&sync,app->pane->screen,app->pane->module,1);
    screen_controls(app,&theme,app->pane->screen,app->pane->module,1);
    assert(hit.result==ELEM_MEDIA_NOW && sync.result==ELEM_SYNC && theme.result==ELEM_FINISH);
    assert(sync.frame.x+sync.frame.w<=hit.frame.x && hit.frame.x+hit.frame.w<=theme.frame.x);
    activate_control(app,ELEM_MEDIA_NOW);
    assert(app_layer(app)==PRESENT_PLAYER && app->leaf==depth);
    rf_media_session_view(session,&view);
    assert(view.entry==same_entry && view.state==RF_MEDIA_SESSION_PAUSED);
    media_place_surface(app);
    assert(!app->media_surface.visible);
    player_tap(app,app->viewport_w-24,22);
    assert(!app_layer(app) && app->leaf==depth);
  }
  activate_control(app,ELEM_MEDIA_NOW);
  app->media_next_poll=SDL_GetTicks();
  media_update(app);
  const int64_t paused_at=view.position_ms;
  tap_player_control(app,ELEM_PLAYER_RATE);
  player_key(app,SDLK_ESCAPE);
  assert(!app->player.rate_open && app->player.open && player_view(app).rate==1.);
  tap_player_control(app,ELEM_PLAYER_RATE);
  player_tap(app,1,1);
  assert(!app->player.rate_open && app->player.open && player_view(app).rate==1.);
  const double steps[]={2.5,.5,1.,1.25,3.,.75,1.5,1.75,2.};
  for (size_t i=0;i<SDL_arraysize(steps);++i) {
    tap_player_control(app,ELEM_PLAYER_RATE);
    assert(app->player.rate_open);
    tap_player_control(app,ELEM_PLAYER_RATE_OPTION+(int)(steps[i]*4)-2);
    assert(!app->player.rate_open);
    player_acknowledgement(app,RF_MEDIA_SESSION_PAUSED,steps[i]);
    rf_media_session_view(session,&view);
    assert(view.rate==steps[i]);
    assert(view.state==RF_MEDIA_SESSION_PAUSED && view.position_ms==paused_at);
  }
  reject_fast_rate=RF_MEDIA_DENIED;
  tap_player_control(app,ELEM_PLAYER_RATE);
  tap_player_control(app,ELEM_PLAYER_RATE_OPTION+10);
  rf_media_host_pump(0);
  rf_media_session_view(session,&view);
  assert(view.rate==2.); /* Denial must not issue a different rate. */
  reject_fast_rate=RF_MEDIA_UNSUPPORTED;
  tap_player_control(app,ELEM_PLAYER_RATE);
  tap_player_control(app,ELEM_PLAYER_RATE_OPTION+10);
  rf_media_host_pump(0);
  assert(player_view(app).rate==2.); /* Never substitute another rate. */
  reject_fast_rate=RF_MEDIA_OK;
  tap_player_control(app,ELEM_PLAYER_DONE);
  assert(!app_layer(app) && player_view(app).entry);
  assert(rf_media_session_command(session,&(RFMediaCommand){.kind=RF_MEDIA_STOP})==RF_MEDIA_OK);
  rf_media_session_view(session,&view);
  assert(!view.entry);
  assert(rf_media_disk_remove(disk,&entry.copy)==RF_MEDIA_OK);
  app->sync.rec_absent=rec_absent;
  puts("PASS: shared speed menu applies only explicitly chosen, supported rates");
}

static int wait_podcast_snapshot(RFListLoader *loader)
{
  for (int i=0;i<500;++i) {
    SDL_LockMutex(loader->lock);
    int ready=loader->podcast.state==POD_LOAD_READY;
    SDL_UnlockMutex(loader->lock);
    if (ready) return 1;
    SDL_Delay(10);
  }
  return 0;
}

static int deny_playlist_read(void *context,int action,const char *table,const char *column,
                              const char *database,const char *trigger)
{
  (void)context; (void)column; (void)database; (void)trigger;
  return action==SQLITE_READ && !strcmp(table,"rec_list_keys") ? SQLITE_DENY : SQLITE_OK;
}

static void podcast_play_and_rejection(App *app,const char *dbpath)
{
  /* Stop the fixture worker before selecting the episode so the request
   * remains pending in the real mailbox while we poll it. */
  RFMediaWorker *worker=app->media_worker;
  assert(worker && rf_noc_outbox_init(&app->store));
  int ready=0;
  for (int i=0;i<500 && !ready;++i) {
    sqlite3_stmt *s=NULL;
    ready=sqlite3_prepare_v2(app->store.db,"SELECT 1 FROM podcast_requests",-1,&s,NULL)==SQLITE_OK;
    sqlite3_finalize(s);
    if (!ready) SDL_Delay(10);
  }
  assert(ready);
  rf_media_worker_stop(worker);
  int closed=0;
  for (int i=0;i<500 && !(closed=rf_media_worker_close(worker)==RF_MEDIA_OK);++i) SDL_Delay(10);
  assert(closed);
  app->media_worker=NULL;
  assert(rf_media_session_command(app->media_session,&(RFMediaCommand){.kind=RF_MEDIA_STOP})==RF_MEDIA_OK);

  const char *id="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  char *seed=sqlite3_mprintf("INSERT INTO rec_sources(stage,id,title,active) VALUES(0,'audio','Show',0);"
    "INSERT INTO rec_shows VALUES(0,'audio','Show',1,1);"
    "INSERT INTO rec_items(stage,id,source,title,read) VALUES(0,%Q,'audio','Podcast audio',0);"
    "INSERT INTO rec_podcasts(stage,id,ref,eligible) VALUES(0,%Q,%Q,1)",id,id,id);
  assert(seed && sqlite3_exec(app->store.db,seed,NULL,NULL,NULL)==SQLITE_OK);
  sqlite3_free(seed);
  app->sync.rec.state=RF_CURRENT;
  const char *other="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  seed=sqlite3_mprintf("UPDATE rec_items SET stamp=100 WHERE id=%Q;"
    "INSERT INTO rec_items(stage,id,source,title,stamp,read) VALUES(0,%Q,'audio','Earlier',50,0);"
    "INSERT INTO rec_podcasts(stage,id,ref,eligible,ordinal,position,duration) VALUES(0,%Q,%Q,1,0,222000,600000)",id,other,other,other);
  assert(seed && sqlite3_exec(app->store.db,seed,NULL,NULL,NULL)==SQLITE_OK);
  sqlite3_free(seed);
  RFPodcastSlot *slots=NULL; size_t count=0,start=0;
  assert(podcast_snapshot(&app->store,"up-next",id,&slots,&count,&start)==RF_MEDIA_OK);
  assert(count==2 && start==1 && !strcmp(slots[0].id,other) && slots[0].bookmark_ms==222000);
  free(slots);
  assert(podcast_snapshot(&app->store,"audio",id,&slots,&count,&start)==RF_MEDIA_OK);
  assert(count==2 && start==0 && !strcmp(slots[1].id,other));
  free(slots);
  assert(go(app,HOME));
  activate_control(app,ELEM_REC);
  assert(media_open(app,LINK_REC_PODCASTS,NULL,RF_MEDIA_ITEMS,NULL,NULL));
  assert(rec_open(app,"up-next","Up Next",0,0));
  int list=app->leaf;
  assert(rec_open(app,id,"Episode notes",1,0)); /* standalone deep link */
  assert(!app->pane->rec.playlist[0]);
  assert(go(app,list));
  assert(rec_open(app,id,"Episode notes",1,1)); /* deliberate playlist selection */
  Pane *notes=app->pane;
  assert(!strcmp(notes->rec.playlist,"up-next"));
  rec_podcast_selected(&app->store,&notes->rec,id);
  assert(podcast_can_play(app,&notes->rec.episode));
  assert(podcast_can_download(app,&notes->rec.episode));
  RFPodEpisode expired=notes->rec.episode;
  expired.retained=0;
  assert(podcast_can_play(app,&expired) && !podcast_can_download(app,&expired));
  rf_media_session_podcast(app->media_session,&(RFMediaPodcastOps){
    .prepare=media_podcast_prepare,.lookup=media_podcast_lookup,.pin=media_podcast_pin});
  app->loader=loader_open(dbpath);
  assert(app->loader);
  /* A failed worker statement must leave neither a half-staged playlist nor
   * an open read transaction. Exercise recovery on the same connection. */
  assert(!sqlite3_set_authorizer(app->loader->store.db,deny_playlist_read,NULL));
  podcast_notes_action(app,notes,ELEM_POD_PLAY);
  assert(wait_podcast_snapshot(app->loader));
  podcast_publish_load(app);
  RFMediaSessionView v;
  rf_media_session_view(app->media_session,&v);
  assert(notes->notice && !v.entry && !app->podcast_loading);
  assert(sqlite3_get_autocommit(app->loader->store.db));
  assert(!sqlite3_set_authorizer(app->loader->store.db,NULL,NULL));
  podcast_notes_action(app,notes,ELEM_POD_PLAY);
  rf_media_session_view(app->media_session,&v);
  assert(!v.entry); /* Play must hand off the archive query before touching the session. */
  assert(wait_podcast_snapshot(app->loader));
  assert(go(app,list));
  podcast_publish_load(app); /* Back discards even a ready snapshot. */
  rf_media_session_view(app->media_session,&v);
  assert(!v.entry && !app->podcast_loading);
  assert(rec_open(app,id,"Episode notes",1,1));
  notes=app->pane;
  podcast_notes_action(app,notes,ELEM_POD_PLAY);
  assert(wait_podcast_snapshot(app->loader));
  RFStore writer;
  assert(rf_store_open(&writer,dbpath)==SQLITE_OK);
  assert(!sqlite3_exec(writer.db,"INSERT INTO rec_pending SELECT id,'newer',1,NULL FROM rec_items WHERE stamp=50",NULL,NULL,NULL));
  podcast_publish_load(app);
  rf_media_session_view(app->media_session,&v);
  assert(!v.entry && app->podcast_loading); /* Retry instead of staging an obsolete playlist. */
  assert(wait_podcast_snapshot(app->loader));
  assert(!sqlite3_exec(writer.db,"DELETE FROM rec_pending WHERE op='newer'",NULL,NULL,NULL));
  podcast_publish_load(app);
  assert(app->podcast_loading); /* Rejection also changes Up Next membership. */
  assert(wait_podcast_snapshot(app->loader));
  assert(rf_store_cursor_set(&writer,RF_REC,"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:2")==SQLITE_OK);
  podcast_publish_load(app);
  assert(app->podcast_loading); /* A new REC publication invalidates the snapshot. */
  assert(wait_podcast_snapshot(app->loader));
  /* Publishing a replacement can preserve the wire cursor. */
  assert(rf_store_cursor_set(&writer,RF_REC,"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:2")==SQLITE_OK);
  podcast_publish_load(app);
  assert(app->podcast_loading && wait_podcast_snapshot(app->loader));
  /* News-only and archived-show marks are real projection changes, but
   * neither can affect the active Up Next playlist. */
  assert(!sqlite3_exec(writer.db,"INSERT INTO rec_sources VALUES(0,'news','News',1,0,0);"
    "INSERT INTO rec_items(stage,id,source,title,stamp,read) VALUES(0,'news-item','news','Story',1,0);"
    "INSERT INTO rec_pending VALUES('news-item','news-mark',1,NULL);"
    "INSERT INTO rec_sources VALUES(0,'archived','Archived',0,0,0);"
    "INSERT INTO rec_shows VALUES(0,'archived','Archived',0,1);"
    "INSERT INTO rec_items(stage,id,source,title,stamp,read) VALUES(0,'archived-episode','archived','Archived episode',1,0);"
    "INSERT INTO rec_pending VALUES('archived-episode','archived-mark',1,NULL)",NULL,NULL,NULL));
  assert(rec_count(&app->store,"unread")==0 && rec_collection_count(&app->store,"played",1)==1);
  /* Unrelated commits on both connections must not keep Play in Preparing. */
  assert(!sqlite3_exec(writer.db,"CREATE TABLE unrelated_write(n);INSERT INTO unrelated_write VALUES(1)",NULL,NULL,NULL));
  rf_store_close(&writer);
  assert(!sqlite3_exec(app->store.db,"INSERT INTO unrelated_write VALUES(2)",NULL,NULL,NULL));
  podcast_publish_load(app);
  assert(!app->podcast_loading);
  rf_media_session_update(app->media_session);
  rf_media_session_view(app->media_session,&v);
  assert(v.podcast && v.state==RF_MEDIA_LOADING && v.error==RF_MEDIA_OK);
  assert(v.index==1 && v.count==2);
  RFControls prev={.find_id=ELEM_PLAYER_PREV};
  player_controls(app,&prev);
  assert(prev.result==ELEM_PLAYER_PREV);
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(app->store.db,"SELECT count(*) FROM podcast_requests WHERE id=?1 AND mode=2",
    -1,&s,NULL)==SQLITE_OK);
  assert(sqlite3_bind_text(s,1,id,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW);
  assert(sqlite3_column_int(s,0)==1);
  sqlite3_finalize(s);

  /* Rejection prevents new local overlays; a transport outage does not. */
  app->sync.rec.state=RF_UNAUTHORIZED;
  assert(!podcast_can_play(app,&notes->rec.episode));
  assert(!podcast_can_download(app,&notes->rec.episode));
  rf_media_session_update(app->media_session);
  rf_media_session_view(app->media_session,&v);
  assert(v.state==RF_MEDIA_SESSION_FAILED && v.error==RF_MEDIA_DENIED);
  RFMediaObservation complete={.kind=RF_MEDIA_OBS_COMPLETE,.item={.scope="podcast"}};
  strcpy(complete.item.id,id);
  assert(media_observe(app,&complete)==RF_MEDIA_OK);
  assert(sqlite3_prepare_v2(app->store.db,"SELECT count(*) FROM rec_pod_pending",-1,&s,NULL)==SQLITE_OK);
  assert(sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,0)==0);
  sqlite3_finalize(s);
  app->sync.rec.state=RF_OFFLINE;
  app->media_status.connection=RF_MEDIA_STALE_REMOTE;
  assert(!podcast_can_download(app,&notes->rec.episode));
  /* Selecting a missing successor has the same preparation path as Retry.
   * A cached catalog alone cannot start this unavailable audio. */
  tap_player_control(app,ELEM_PLAYER_TOGGLE);
  rf_media_session_view(app->media_session,&v);
  assert(v.entry && !strcmp(v.entry->label.item.id,id));
  assert(v.state==RF_MEDIA_SESSION_FAILED && v.error==RF_MEDIA_OFFLINE);
  assert(media_observe(app,&complete)==RF_MEDIA_OK);
  assert(sqlite3_prepare_v2(app->store.db,"SELECT count(*) FROM rec_pod_pending",-1,&s,NULL)==SQLITE_OK);
  assert(sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,0)==1);
  sqlite3_finalize(s);
}

static void catalog_attach_respects_cached_denial(const char *state,int lock_reader)
{
  App *app=calloc(1,sizeof *app);
  assert(app);
  RFNocProfile profile={0};
  assert(snprintf(profile.db,sizeof profile.db,"%s/startup-%d.sqlite",state,lock_reader)<(int)sizeof profile.db);
  assert(rf_store_open(&app->store,profile.db)==SQLITE_OK);
  RFMediaDisk *disk=NULL;
  RFMediaStore *writer=NULL;
  assert(rf_media_disk_open(&disk,"startup-ui")==RF_MEDIA_OK);
  assert(rf_media_store_open(&writer,&app->store,disk)==RF_MEDIA_OK);
  RFMediaRow playlist={.key={"rec","ytp_denied"},.entry.label.title="Not visible after rejection"};
  RFMediaChange change={RF_MEDIA_PLAYLISTS,playlist.key,0,&playlist};
  assert(rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK);
  rf_media_store_close(writer);
  rf_media_disk_close(disk);
  assert(rf_store_pref_set(&app->store,"media-auth-v1","none")==SQLITE_OK);
  if (lock_reader) assert(sqlite3_exec(app->store.db,"PRAGMA journal_mode=DELETE",NULL,NULL,NULL)==SQLITE_OK);
  RFStore peer={0};
  assert(rf_store_connect(&peer,profile.db)==SQLITE_OK);
  if (!lock_reader) assert(sqlite3_exec(peer.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_media_worker_open(&app->media_worker,&profile,"startup-ui")==RF_MEDIA_OK);
  rf_media_worker_foreground(app->media_worker,0);
  if (lock_reader) {
    /* An exclusive rollback-journal lock also blocks reads. Take it after
     * the worker publishes readiness but before the UI's first poll. */
    for (int n=0;n<300 && !rf_media_worker_status(app->media_worker).catalog_ready;++n) SDL_Delay(10);
    assert(rf_media_worker_status(app->media_worker).catalog_ready);
    assert(sqlite3_exec(peer.db,"BEGIN EXCLUSIVE",NULL,NULL,NULL)==SQLITE_OK);
    media_update(app);
    assert(!app->media_store && app->media_open_error==RF_MEDIA_BUSY);
    assert(sqlite3_exec(peer.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  }
  RFMediaPane *view=calloc(1,sizeof *view);
  assert(view);
  view->table=RF_MEDIA_PLAYLISTS;
  for (int n=0;n<300 && !app->media_store;++n) {
    media_update(app);
    media_rows_read(app,&app->panes[LIST],view);
    assert(!view->count); /* No intermediate frame exposes the cached title. */
    if (!app->media_store) SDL_Delay(10);
  }
  assert(app->media_store && app->media_status.access==RF_ACCESS_REJECTED);
  RFMediaRow stored={0};
  assert(rf_media_store_get(app->media_store,RF_MEDIA_PLAYLISTS,&playlist.key,&stored)==RF_MEDIA_OK);
  assert(!strcmp(playlist.entry.label.title,stored.entry.label.title));
  if (!lock_reader) assert(sqlite3_exec(peer.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  rf_store_close(&peer);
  media_stop(app);
  int drained=0;
  for (int n=0;n<300 && !(drained=media_drain(app));++n) SDL_Delay(10);
  assert(drained);
  rf_store_close(&app->store);
  free(view);
  free(app);
}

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
  RFListView receipts={.offset={0,104},.bubble={130},.flags={24}};
  assert(chat_bubble(&receipts,0,1,320,0).h==76);
  RFChatFlag names={.seen=1,.grouped=1,.count=9,.names={"Alex","Ken","Yuki"}};
  assert(chat_badges(&names,320,0)>0 && chat_badges(&names,320,0)<=RF_BADGES);
  assert(chat_badges(&names,180,1)==0);
  RFMediaDisk *disk=NULL;
  RFMediaStore *projector=NULL;
  char dbpath[1024];
  assert(snprintf(dbpath,sizeof dbpath,"%s/cache.sqlite",state)<(int)sizeof dbpath);
  assert(mkdir(state,0700)==0);
  catalog_attach_respects_cached_denial(state,0);
  catalog_attach_respects_cached_denial(state,1);
  assert(rf_store_open(&app->store,dbpath)==SQLITE_OK);
  assert(rf_media_disk_open(&disk,"ui-fixture")==RF_MEDIA_OK);
  assert(rf_media_store_open(&projector,&app->store,disk)==RF_MEDIA_OK);
  artwork_pressure(app);
  fixture(projector,disk);
  capture_live_view_basis(projector);
  rf_media_store_close(projector);
  assert(rf_media_store_open(&app->media_store,&app->store,NULL)==RF_MEDIA_OK);
  assert(rf_media_host_mount("ui-fixture")==RF_MEDIA_OK);
  app->media_mounted=1;
  assert(media_session_open(app,media_observe)==RF_MEDIA_OK);
  rf_media_session_local_failure(app->media_session,media_local_failure);
  navigate_and_play(app);
  occurrence_round_trip(app,disk);
  empty_playlist(app,disk);
  playlist_window(app,disk);
  reusable_player(app,disk,argv[1],argv[2]);
  podcast_speed_button(app,disk,argv[1]);
  lost_copy_in_foreground(app,disk,dbpath);
  podcast_play_and_rejection(app,dbpath);
  loader_close(app->loader);
  app->loader=NULL;
  media_stop(app);
  int drained=0;
  for (int n=0;n<500 && !(drained=media_drain(app));++n) SDL_Delay(10);
  assert(drained);
  rf_store_close(&app->store);
  for (int i=0;i<=LAST_DEPTH;i++) free(app->panes[i].media);
  ghost_clear(&app->ghost);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
}
