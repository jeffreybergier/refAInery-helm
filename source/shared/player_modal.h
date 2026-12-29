/* The session outlives the presentation. No pane, list or platform player UI. */
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, scope=range_start, role=Implementation)
enum { PLAYER_BAR=48, PLAYER_HIDE_MS=5000 };

static void player_present(App *app)
{
  memset(&app->player,0,sizeof app->player);
  app->player.open=app->dirty=1;
  app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
}

static RFMediaSessionView player_view(App *app)
{
  RFMediaSessionView view={0};
  if (app->media_session) rf_media_session_view(app->media_session,&view);
  return view;
}

static int player_video(const RFMediaSessionView *v)
{
  return v->entry && !strncmp(v->entry->copy.mime,"video/",6) && !v->audio_only &&
    v->state!=RF_MEDIA_SESSION_FAILED;
}

static void player_done(App *app)
{
  RFMediaSessionView v=player_view(app);
  media_surface(app,(RFMediaSurface){0});
  if (v.entry && v.state!=RF_MEDIA_PLAYING) media_command(app,(RFMediaCommand){.kind=RF_MEDIA_STOP});
  memset(&app->player,0,sizeof app->player);
  app->dirty=1;
}

static void player_tick(App *app,const RFMediaSessionView *v,Uint32 now)
{
  if (!player_video(v) || v->state!=RF_MEDIA_PLAYING || app->background ||
      app->media_state!=v->state || app->media_index!=v->index) {
    app->player.hide_at=now+PLAYER_HIDE_MS;
    app->player.hidden=0;
  } else if (!app->player.pressed && !app->player.hidden && SDL_TICKS_PASSED(now,app->player.hide_at)) {
    app->player.hidden=app->dirty=1;
  }
}

/* Both adapters composite video above SDL. Reserve only the player's bars,
 * never a pane or the underlying navigation bar. Convert to drawable pixels. */
static void media_place_surface(App *app)
{
  RFMediaSurface surface={0};
  if (app->player.open && app->media_foreground && !app->background) {
    RFMediaSessionView v=player_view(app);
    int dw,dh;
    if (player_video(&v) && app->viewport_h>0 && app->viewport_w>0 &&
        !SDL_GetRendererOutputSize(app->renderer,&dw,&dh)) {
      double scale=fmin((double)dw/app->viewport_w,(double)dh/app->viewport_h);
      int gap=app->player.hidden ? 0 : PLAYER_BAR;
      int top=(int)ceil((dh-app->viewport_h*scale)/2+(app->viewport_top+gap)*scale);
      int bottom=(int)floor((dh-app->viewport_h*scale)/2+(app->viewport_top+app->height-gap)*scale);
      if (bottom>top && dw>0) surface=(RFMediaSurface){0,top,dw,bottom-top,1};
    }
  }
  media_surface(app,surface);
}

static void player_button(RFControls *pass,int id,int x,int y,RFIcon icon,const char *label,int enabled,int on)
{
  RFState state=rf_control(pass,(RFControl){.id=id,.frame={x,y,PLAYER_BAR,PLAYER_BAR},
    .style=RF_CUSTOM,.title=label,.disabled=!enabled,.selected=on});
  if (!pass->paint) return;
  const RFTheme *t=pass->paint->theme;
  rf_icon(pass->paint,icon,x+PLAYER_BAR/2,y+PLAYER_BAR/2,
    !enabled ? t->edge : state==RF_STATE_PRESSED ? t->signal : on ? t->brass : t->ink);
}

static SDL_Rect player_track(const App *app)
{
  int inset=app->viewport_w>=500 ? 78 : 12;
  return (SDL_Rect){PLAYER_BAR+inset,app->height-PLAYER_BAR,app->viewport_w-3*PLAYER_BAR-2*inset,PLAYER_BAR};
}

static void player_timeline(App *app,RFControls *pass,const RFMediaSessionView *v)
{
  SDL_Rect r=player_track(app);
  rf_control(pass,(RFControl){.id=ELEM_MEDIA_SEEK,.frame=r,.style=RF_CUSTOM,
    .title="Playback position",.disabled=!v->can_seek});
  if (!pass->paint) return;
  int64_t pos=app->player.pressed==ELEM_MEDIA_SEEK ? app->player.scrub_ms : v->position_ms;
  int progress=v->duration_ms>0 ? (int)(r.w*fmin(1.,fmax(0.,(double)pos/v->duration_ms))) : 0;
  int mid=r.y+r.h/2;
  rf_fill(app->renderer,(SDL_Rect){r.x,mid-2,r.w,4},app->theme->edge);
  if (progress) rf_fill(app->renderer,(SDL_Rect){r.x,mid-2,progress,4},app->theme->brass);
  if (v->can_seek) rf_icon(&app->ui,RF_ICON_DOT,r.x+progress,mid,app->theme->brass);
  if (app->viewport_w>=500) {
    char elapsed[32],remaining[32];
    media_time(elapsed,sizeof elapsed,pos);
    if (v->duration_ms>0 && pos>=0) {
      remaining[0]='-';
      media_time(remaining+1,sizeof remaining-1,SDL_max(0,v->duration_ms-pos));
    } else strcpy(remaining,"—");
    rf_center_label(&app->ui,(SDL_Rect){r.x-78,r.y,70,r.h},elapsed,12,app->theme->dim);
    rf_center_label(&app->ui,(SDL_Rect){r.x+r.w+8,r.y,70,r.h},remaining,12,app->theme->dim);
  }
}

static void player_controls(App *app,RFControls *pass)
{
  RFMediaSessionView v=player_view(app);
  int w=app->viewport_w,h=app->height,bar=app->player.hidden ? 0 : PLAYER_BAR;
  int video=player_video(&v), playing=v.state==RF_MEDIA_PLAYING;
  SDL_Rect stage={0,bar,w,h-2*bar};
  if (pass->paint) {
    rf_fill(app->renderer,stage,video ? (SDL_Color){0,0,0,255} : app->theme->soot);
    if (!v.entry || v.state==RF_MEDIA_SESSION_FAILED)
      rf_empty_state(&app->ui,stage,RF_ICON_VIDEO_SLASH,!v.entry ?
        (app->media_player_error<0 ? media_error(app->media_player_error) : "Nothing playing") : "Unable to play this item");
    else if (!video) rf_empty_state(&app->ui,stage,RF_ICON_HEADPHONES,"Audio Only");
  }
  if (video && playing) rf_control(pass,(RFControl){.id=ELEM_PLAYER_VIDEO,.style=RF_CUSTOM,
    .frame=stage,.title=bar ? "Hide controls" : "Show controls"});
  if (!bar) return;
  if (pass->paint) {
    rf_fill(app->renderer,(SDL_Rect){0,0,w,bar},app->theme->dark);
    rf_fill(app->renderer,(SDL_Rect){0,h-bar,w,bar},app->theme->dark);
    const char *title=v.entry ? v.entry->label.title : "";
    char time[32];
    if (app->player.pressed==ELEM_MEDIA_SEEK) {
      media_time(time,sizeof time,app->player.scrub_ms);
      title=time;
    } else if (v.state==RF_MEDIA_LOADING) title="Loading…";
    else if (v.state==RF_MEDIA_SESSION_INTERRUPTED) title="Playback interrupted";
    else if (v.error==RF_MEDIA_DENIED) title="Tap Play to start";
    else if (v.error<0 && v.error!=app->media_observation) title=media_error(v.error);
    else if (v.entry && app->media_observation<0) title="REC progress not accepted";
    if (*title) rf_center_label(&app->ui,(SDL_Rect){72,0,w-144,bar},title,15,app->theme->ink);
  }
  int available=v.entry && v.state!=RF_MEDIA_LOADING;
  if (v.entry && !strncmp(v.entry->copy.mime,"video/",6))
    player_button(pass,ELEM_PLAYER_AUDIO,0,0,RF_ICON_HEADPHONES,v.audio_only ? "Show video" : "Audio Only",
      available && v.state!=RF_MEDIA_SESSION_FAILED && v.state!=RF_MEDIA_SESSION_COMPLETE,v.audio_only);
  rf_header_action(pass,ELEM_PLAYER_DONE,(SDL_Rect){w-72,0,72,bar},"Done",0);
  int long_item=v.duration_ms>RF_MEDIA_SHORT_MS;
  player_button(pass,ELEM_PLAYER_PREV,0,h-bar,long_item ? RF_ICON_ROTATE_LEFT : RF_ICON_BACKWARD_FAST,
    long_item ? "Back 30 seconds" : v.duration_ms>=0 && v.position_ms>RF_MEDIA_RESTART_MS ? "Restart item" : "Previous item",v.can_prev,0);
  player_timeline(app,pass,&v);
  player_button(pass,ELEM_PLAYER_NEXT,w-2*bar,h-bar,long_item ? RF_ICON_ROTATE_RIGHT : RF_ICON_FORWARD_FAST,
    long_item ? "Forward 60 seconds" : "Next item",v.can_next,0);
  player_button(pass,ELEM_PLAYER_TOGGLE,w-bar,h-bar,playing ? RF_ICON_PAUSE : RF_ICON_PLAY,
    playing ? "Pause" : v.state==RF_MEDIA_SESSION_FAILED ? "Retry playback" : v.state==RF_MEDIA_SESSION_COMPLETE ? "Replay" : "Play",available,0);
}

static void player_activate(App *app,int id)
{
  RFMediaSessionView v=player_view(app);
  RFMediaCommand c={0};
  switch (id) {
    case ELEM_PLAYER_DONE: player_done(app); return;
    case ELEM_PLAYER_AUDIO: c.kind=RF_MEDIA_AUDIO_ONLY; c.enabled=!v.audio_only; break;
    case ELEM_PLAYER_PREV: c.kind=RF_MEDIA_PREV; break;
    case ELEM_PLAYER_NEXT: c.kind=RF_MEDIA_NEXT; break;
    case ELEM_PLAYER_TOGGLE: c.kind=v.state==RF_MEDIA_PLAYING ? RF_MEDIA_PAUSE : RF_MEDIA_PLAY; break;
    default: return;
  }
  media_command(app,c);
}

static void player_pointer(App *app,int event,int x,int y)
{
  if (event==1 && !app->player.pressed) return;
  RFControls hit={.x=x,.y=y};
  player_controls(app,&hit);
  app->dirty=1;
  app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
  RFMediaSessionView v=player_view(app);
  if (!event) {
    app->player.pressed=hit.result;
    if (v.entry) {
      app->player.item=v.entry->label.item;
      app->player.occurrence=v.entry->occurrence;
      app->player.index=v.index;
    }
  }
  int id=app->player.pressed;
  if (event==2) app->player.pressed=0;
  /* A drag must never seek a new occurrence after automatic advancement. */
  if (id!=ELEM_PLAYER_DONE && (!v.entry || app->player.index!=v.index ||
      !rf_media_ui_key_equal(&app->player.item,&v.entry->label.item) ||
      !rf_media_ui_key_equal(&app->player.occurrence,&v.entry->occurrence))) return;
  if (id==ELEM_MEDIA_SEEK && v.can_seek) {
    SDL_Rect r=player_track(app);
    app->player.scrub_ms=rf_media_ui_seek(v.duration_ms,x-r.x,r.w);
    if (event==2 && app->player.scrub_ms>=0)
      media_command(app,(RFMediaCommand){.kind=RF_MEDIA_SEEK,.position_ms=app->player.scrub_ms});
  } else if (event==2 && id && id==hit.result) {
    if (id==ELEM_PLAYER_VIDEO) {
      Uint32 now=SDL_GetTicks();
      /* Two taps restore the original chrome and switch aspect fit/fill. */
      app->player.hidden=!app->player.hidden;
      if (app->player.last_tap && now-app->player.last_tap<300 &&
          abs(x-app->player.tap_x)<24 && abs(y-app->player.tap_y)<24) {
        app->player.last_tap=0;
        media_command(app,(RFMediaCommand){.kind=RF_MEDIA_FILL,.enabled=!v.fill});
      } else {
        app->player.last_tap=now;
        app->player.tap_x=x;
        app->player.tap_y=y;
      }
    } else {
      app->player.last_tap=0;
      player_activate(app,id);
    }
  }
}

static void player_key(App *app,SDL_Keycode key)
{
  if (key==SDLK_ESCAPE) { player_done(app); return; }
  app->player.hidden=0;
  app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
  app->dirty=1;
  RFControls hit={.find_id=key==SDLK_SPACE ? ELEM_PLAYER_TOGGLE :
    key==SDLK_LEFT ? ELEM_PLAYER_PREV : key==SDLK_RIGHT ? ELEM_PLAYER_NEXT : 0};
  if (!hit.find_id) return;
  player_controls(app,&hit);
  if (hit.result) player_activate(app,hit.result);
}
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, scope=range_end)
