#include "bench_player_fixture.h"
#include "fixtures.h"

#define BENCH_PLAYER_NS "helmbench-player-fixture"
#define BENCH_PLAYER_EPISODE "00000000000000000000000000000000000000000000000000000000000003e9"
static const RFMediaKey bench_player_video_key={"rec",BENCH_VIDEO};

static int bench_project_player_video(App *app,RFMediaDisk *disk,const RFMediaRow *row)
{
  RFMediaStore *writer=NULL;
  if (rf_media_store_open(&writer,&app->store,disk)!=RF_MEDIA_OK) return 0;
  RFMediaChange change={RF_MEDIA_DEVICE_COPIES,bench_player_video_key,!row,row};
  int ok=rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK;
  rf_media_store_close(writer);
  return ok;
}

static int bench_players_reset(App *app)
{
  /* The iOS fixture database persists between launches. Keep the original
   * journey's intentionally empty lists empty until the player tail starts. */
  RFMediaDisk *disk=NULL;
  if (rf_media_disk_open(&disk,BENCH_PLAYER_NS)!=RF_MEDIA_OK) return 0;
  int ok=bench_project_player_video(app,disk,NULL);
  rf_media_disk_close(disk);
  return ok && (!rec_podcast_has_files(&app->store) ||
    bench_sql(&app->store,"DELETE FROM podcast_files WHERE id='" BENCH_PLAYER_EPISODE "'"));
}

static int bench_players_start(App *app)
{
  if (app->noc || app->media_worker || app->media_session) return 0;
  RFMediaRow row;
  if (rf_media_store_get(app->media_store,RF_MEDIA_ITEMS,&bench_player_video_key,&row)!=RF_MEDIA_OK) return 0;
  row.device_playable=1;
  row.entry.copy=(RFMediaCopy){.item=bench_player_video_key,.representation={"rec","rcf_bench_video"},
    .revision=BENCH_VIDEO_REVISION,.mime="video/mp4",.bytes=sizeof bench_fixture_video};
  row.entry.duration_ms=BENCH_FIXTURE_MS;
  RFMediaDisk *disk=NULL;
  if (rf_media_disk_open(&disk,BENCH_PLAYER_NS)!=RF_MEDIA_OK) return 0;
  char duration[160];
  sqlite3_snprintf(sizeof duration,duration,"UPDATE rec_podcasts SET duration=%d WHERE stage=0 AND id='"
    BENCH_PLAYER_EPISODE "'",BENCH_FIXTURE_MS);
  int ok=bench_publish_file(disk,&row.entry.copy,bench_fixture_video) &&
    bench_project_player_video(app,disk,&row) && bench_sql(&app->store,duration) &&
    rf_bench_publish_podcast(&app->store,disk,BENCH_PLAYER_EPISODE,bench_fixture_podcast,sizeof bench_fixture_podcast);
  rf_media_disk_close(disk);
  if (!ok) return 0;
#ifdef __IPHONEOS__
  const RFIOSMediaFiles files={.acquire=rf_ios_native_lease_acquire,.release=rf_ios_native_lease_release};
  app->media_player_error=rf_ios_media_mount(app->window,app->renderer,BENCH_PLAYER_NS,&files);
#else
  app->media_player_error=rf_media_host_mount(BENCH_PLAYER_NS);
#endif
  app->media_mounted=app->media_player_error==RF_MEDIA_OK;
  if (!app->media_mounted) return 0;
  /* No observation sink, so playing synthetic items never stages progress
   * intents. The normal local copy, lookup and pin checks remain in place. */
  app->media_player_error=rf_media_session_open(&app->media_session,NULL,app);
  if (app->media_player_error!=RF_MEDIA_OK) return 0;
  rf_media_session_podcast(app->media_session,&(RFMediaPodcastOps){
    .prepare=media_podcast_prepare,.lookup=media_podcast_lookup,.pin=media_podcast_pin});
  app->media_foreground=1;
  app->media_last_pump=SDL_GetTicks();
  return 1;
}

/* App-level player input is routed separately from pane controls. Query the
 * same geometry and hit-test as player_pointer, then let route_pointer act. */
static int bench_player_box(App *app,int id,SDL_Rect *box)
{
  RFControls pass={.find_id=id};
  if (app_layer(app)!=PRESENT_PLAYER) return 0;
  player_controls(app,&pass);
  if (pass.result!=id) return 0;
  SDL_Rect b=pass.frame;
  if (b.x<0 || b.y<0 || b.w<=0 || b.h<=0 || b.x+b.w>app->width ||
      b.y+b.h+app->overlay.offset>app->height) return 0;
  pass=(RFControls){.x=b.x+b.w/2,.y=b.y+b.h/2};
  player_controls(app,&pass);
  if (pass.result!=id) return 0;
  *box=b;
  return 1;
}

static int bench_player_control(App *app,int id)
{
  SDL_Rect box;
  return bench_player_box(app,id,&box);
}

static int bench_youtube_playable(App *app)
{
  if (!bench_playlist(app)) return 0;
  const RFMediaPane *v=app->pane->media;
  const RFMediaVideo *row=&v->videos[0];
  return !v->first && !app->pane->video_dialog && !strcmp(row->label.item.id,BENCH_VIDEO) &&
    row->playable && extra_control(app,ELEM_ROWS);
}

static int bench_player_video(App *app,RFMediaSessionView v)
{
  return bench_playlist(app) && !app->pane->video_dialog && v.entry && !v.podcast && v.count==1 && !v.index &&
    !strcmp(v.entry->label.title,BENCH_VIDEO_TITLE) && !strcmp(v.entry->label.item.id,BENCH_VIDEO) &&
    !strcmp(v.entry->occurrence.id,"yte_bench_000") && !strcmp(v.entry->copy.mime,"video/mp4") &&
    !strcmp(v.entry->copy.revision,BENCH_VIDEO_REVISION) && v.entry->copy.bytes==sizeof bench_fixture_video &&
    v.error==RF_MEDIA_OK;
}

static int bench_video_showing(App *app)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_video(app,v) && v.state==RF_MEDIA_PLAYING && v.position_ms>0 &&
    app->media_surface.visible && !app->player.hidden && !player_fading(app) &&
    bench_player_control(app,ELEM_PLAYER_DONE) && bench_player_control(app,ELEM_PLAYER_TOGGLE);
}

static int bench_video_hidden(App *app)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_video(app,v) && v.state==RF_MEDIA_PLAYING && app->media_surface.visible &&
    app->player.hidden && !player_fading(app) && bench_player_control(app,ELEM_PLAYER_VIDEO) &&
    !bench_player_control(app,ELEM_PLAYER_DONE) && !bench_player_control(app,ELEM_PLAYER_TOGGLE);
}

static int bench_video_mode(App *app,int fill,int audio)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_video(app,v) && v.state==RF_MEDIA_SESSION_PAUSED && !app->player.hidden &&
    !player_fading(app) && v.fill==fill && v.audio_only==audio && app->media_surface.visible==!audio &&
    bench_player_control(app,ELEM_PLAYER_SCALE)==!audio && bench_player_control(app,ELEM_PLAYER_AUDIO) &&
    bench_player_control(app,ELEM_PLAYER_TOGGLE) && bench_player_control(app,ELEM_PLAYER_DONE);
}

static int bench_video_paused(App *app) { return bench_video_mode(app,0,0); }
static int bench_video_fill(App *app) { return bench_video_mode(app,1,0); }
static int bench_video_audio(App *app) { return bench_video_mode(app,0,1); }

static int bench_video_done(App *app)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_video(app,v) && v.state==RF_MEDIA_SESSION_PAUSED && !app->media_surface.visible;
}

static int bench_saved_episode(App *app)
{ return extra_podcast_list(app,"downloaded","Downloaded on this device",1,1,1,0,0); }

static int bench_player_notes(App *app)
{
  return bench_notes(app) && !strcmp(app->pane->rec.playlist,"downloaded") &&
    app->pane->rec.episode.file==POD_READY && !podcast_online(app) && extra_control(app,ELEM_POD_PLAY);
}

static int bench_player_podcast(App *app,RFMediaSessionView v)
{
  return v.entry && v.podcast && v.count==1 && !v.index &&
    !strcmp(v.entry->label.item.id,BENCH_PLAYER_EPISODE) &&
    !strcmp(v.entry->label.title,"Synthetic episode 0001: Test broadcast") &&
    !strcmp(v.entry->copy.mime,"audio/mp4") && v.entry->copy.bytes==sizeof bench_fixture_podcast &&
    v.error==RF_MEDIA_OK && !app->media_surface.visible;
}

static int bench_podcast_state(App *app,RFMediaPlayback state,double rate)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_podcast(app,v) && v.state==state && v.position_ms>0 && v.rate==rate &&
    !app->player.rate_open && bench_player_control(app,ELEM_PLAYER_DONE) &&
    bench_player_control(app,ELEM_PLAYER_TOGGLE) && bench_player_control(app,ELEM_PLAYER_RATE);
}

static int bench_podcast_playing(App *a) { return bench_notes(a) && bench_podcast_state(a,RF_MEDIA_PLAYING,1.); }
static int bench_podcast_paused(App *a) { return bench_notes(a) && bench_podcast_state(a,RF_MEDIA_SESSION_PAUSED,1.); }
static int bench_podcast_rate_set(App *a) { return bench_notes(a) && bench_podcast_state(a,RF_MEDIA_SESSION_PAUSED,1.25); }
static int bench_podcast_resumed(App *a) { return bench_notes(a) && bench_podcast_state(a,RF_MEDIA_PLAYING,1.25); }

#define BENCH_RATE_125 (ELEM_PLAYER_RATE_OPTION+3)
static int bench_podcast_rate_open(App *app)
{
  RFMediaSessionView v=player_view(app);
  return bench_notes(app) && bench_player_podcast(app,v) && app->player.rate_open && v.rate==1. &&
    v.state==RF_MEDIA_SESSION_PAUSED && bench_player_control(app,BENCH_RATE_125) &&
    !bench_player_control(app,ELEM_PLAYER_TOGGLE);
}

static int bench_podcast_done(App *app)
{
  RFMediaSessionView v=player_view(app);
  return bench_player_notes(app) && bench_player_podcast(app,v) && v.state==RF_MEDIA_PLAYING && v.rate==1.25;
}

enum { BENCH_NOW_ROW=5 };
static int64_t bench_before_reopen;

static int bench_now_playing_row(App *app)
{
  RFMediaSessionView v=player_view(app);
  if (!bench_rec_menu(app) || !bench_player_podcast(app,v) || v.state!=RF_MEDIA_PLAYING || v.rate!=1.25 ||
      v.position_ms<=0 || !extra_control(app,ELEM_ROWS+BENCH_NOW_ROW)) return 0;
  const RFMediaPane *menu=app->pane->media;
  if (menu->n<=BENCH_NOW_ROW || menu->lines[BENCH_NOW_ROW].kind!=MV_ROUTE ||
      menu->lines[BENCH_NOW_ROW].value!=LINK_REC_NOW || strcmp(menu->lines[BENCH_NOW_ROW].title,"Now Playing")) return 0;
  bench_before_reopen=v.position_ms;
  return 1;
}

static int bench_now_playing_open(App *app)
{
  return bench_rec_menu(app) && bench_before_reopen>0 && player_view(app).position_ms>=bench_before_reopen &&
    bench_podcast_state(app,RF_MEDIA_PLAYING,1.25);
}

#define PLAYER_TAP(name,id,check) {name,BENCH_TAP,id,check,PRESENT_PLAYER,0}
#define PLAYER_SLIDE(name,id,check) {name,BENCH_SLIDE,id,check,0,0}
static const BenchStep journey_players[] = {
  {"player-rec",BENCH_ROOM,ELEM_REC,bench_rec_menu,0,0},
  PLAYER_SLIDE("player-youtube",ELEM_ROWS+2,bench_youtube),
  PLAYER_SLIDE("player-youtube-playlist",ELEM_ROWS,bench_youtube_playable),
  PLAYER_TAP("player-youtube-open",ELEM_ROWS,bench_video_showing),
  PLAYER_TAP("player-youtube-hide",ELEM_PLAYER_VIDEO,bench_video_hidden),
  PLAYER_TAP("player-youtube-show",ELEM_PLAYER_VIDEO,bench_video_showing),
  PLAYER_TAP("player-youtube-pause",ELEM_PLAYER_TOGGLE,bench_video_paused),
  PLAYER_TAP("player-scale-fill",ELEM_PLAYER_SCALE,bench_video_fill),
  PLAYER_TAP("player-scale-fit",ELEM_PLAYER_SCALE,bench_video_paused),
  PLAYER_TAP("player-audio-only",ELEM_PLAYER_AUDIO,bench_video_audio),
  PLAYER_TAP("player-show-video",ELEM_PLAYER_AUDIO,bench_video_paused),
  {"player-youtube-done",BENCH_TAP,ELEM_PLAYER_DONE,bench_video_done,0,0},
  PLAYER_SLIDE("player-back-to-youtube",ELEM_BACK,bench_youtube),
  PLAYER_SLIDE("player-back-to-rec",ELEM_BACK,bench_rec_menu),
  PLAYER_SLIDE("player-podcasts",ELEM_ROWS+1,bench_podcasts),
  PLAYER_SLIDE("player-downloaded",ELEM_ROWS+3,bench_saved_episode),
  PLAYER_SLIDE("player-notes",ELEM_ROWS,bench_player_notes),
  PLAYER_TAP("player-podcast-open",ELEM_POD_PLAY,bench_podcast_playing),
  PLAYER_TAP("player-podcast-pause",ELEM_PLAYER_TOGGLE,bench_podcast_paused),
  PLAYER_TAP("player-podcast-rate-menu",ELEM_PLAYER_RATE,bench_podcast_rate_open),
  PLAYER_TAP("player-podcast-rate",BENCH_RATE_125,bench_podcast_rate_set),
  PLAYER_TAP("player-podcast-resume",ELEM_PLAYER_TOGGLE,bench_podcast_resumed),
  {"player-podcast-done",BENCH_TAP,ELEM_PLAYER_DONE,bench_podcast_done,0,0},
  PLAYER_SLIDE("player-back-to-downloaded",ELEM_BACK,bench_saved_episode),
  PLAYER_SLIDE("player-back-to-podcasts",ELEM_BACK,bench_podcasts),
  PLAYER_SLIDE("player-rec-now-playing",ELEM_BACK,bench_now_playing_row),
  PLAYER_TAP("player-now-playing",ELEM_ROWS+BENCH_NOW_ROW,bench_now_playing_open),
  {"player-now-playing-done",BENCH_TAP,ELEM_PLAYER_DONE,bench_now_playing_row,0,0},
};
#undef PLAYER_TAP
#undef PLAYER_SLIDE
#undef BENCH_RATE_125
