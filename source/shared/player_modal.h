/* The session outlives the presentation. No pane, list or platform player UI. */
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, scope=range_start, role=Implementation)
enum { PLAYER_BAR=48, PLAYER_RATE_WIDTH=56, PLAYER_TIME_WIDTH=64, PLAYER_RATES=11 };
static void player_rate_menu(App *,RFControls *,double);
static void dismiss_presentation(App *app,int id,Uint32 now);

static void player_present(App *app)
{
  memset(&app->player,0,sizeof app->player);
  app->player.open=app->dirty=1;
  app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
}

static int player_video(const RFMediaSessionView *v)
{
  return v->entry && !strncmp(v->entry->copy.mime,"video/",6) && !v->audio_only &&
    v->state!=RF_MEDIA_SESSION_FAILED;
}

static void player_done(App *app)
{
  media_surface(app,(RFMediaSurface){0});
  memset(&app->player,0,sizeof app->player);
  app->dirty=1;
}

/* Drive the fade at display cadence, independently of media polling. Keep
 * the same position on reversal so a tap never snaps the controls. */
static int player_fading(const App *app)
{
  return app->player.open && app->player.fade_ms!=(app->player.hidden ? PLAYER_FADE_MS : 0);
}

static void player_hide_controls(App *app,int hidden,Uint32 now)
{
  if (app->player.hidden==hidden) return;
  app->player.hidden=hidden;
  app->player.fade_tick=now;
  if (!app->animate_feedback) app->player.fade_ms=hidden ? PLAYER_FADE_MS : 0;
  app->dirty=1;
}

static void player_advance_fade(App *app,Uint32 now)
{
  if (!SDL_TICKS_PASSED(now,app->player.fade_tick)) return;
  int elapsed=(int)SDL_min(now-app->player.fade_tick,(Uint32)PLAYER_FADE_MS);
  app->player.fade_tick=now;
  app->player.fade_ms=app->player.hidden ? SDL_min(PLAYER_FADE_MS,app->player.fade_ms+elapsed) :
    SDL_max(0,app->player.fade_ms-elapsed);
  app->dirty=1;
}

static void player_tick(App *app,const RFMediaSessionView *v,Uint32 now)
{
  if (app->player.rate_open && (app->media_index!=v->index || !v->entry ||
      (v->state!=RF_MEDIA_PLAYING && v->state!=RF_MEDIA_SESSION_PAUSED))) app->player.rate_open=0;
  if (app->player.rate_open || !player_video(v) || v->state!=RF_MEDIA_PLAYING || app->background ||
      app->media_state!=v->state || app->media_index!=v->index) {
    app->player.hide_at=now+PLAYER_HIDE_MS;
    player_hide_controls(app,0,now);
  } else if (!app->player.pressed && !app->player.hidden && SDL_TICKS_PASSED(now,app->player.hide_at)) {
    app->player.last_tap=0;
    player_hide_controls(app,1,now);
  }
}

/* Video stays behind the entire SDL presentation. Only the modal transition
 * translates the surface; control visibility never changes its geometry. */
static void media_place_surface(App *app)
{
  RFMediaSurface surface={0};
  if (app->player.open && app->media_foreground && !app->background) {
    RFMediaSessionView v=player_view(app);
    int dw,dh;
    if (player_video(&v) && app->viewport_h>0 && app->viewport_w>0 &&
        !SDL_GetRendererOutputSize(app->renderer,&dw,&dh)) {
      double scale=fmin((double)dw/app->viewport_w,(double)dh/app->viewport_h);
      int top=(int)round((dh-app->viewport_h*scale)/2+(app->viewport_top+app->overlay.offset)*scale);
      int height=(int)round(app->height*scale);
      if (height>0 && dw>0) surface=(RFMediaSurface){0,top,dw,height,1};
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

static SDL_Rect player_rate_box(const App *app)
{
  return (SDL_Rect){app->viewport_w-PLAYER_BAR-PLAYER_RATE_WIDTH,app->height-PLAYER_BAR,PLAYER_RATE_WIDTH,PLAYER_BAR};
}

static SDL_Rect player_track(const App *app)
{
  SDL_Rect rate=player_rate_box(app);
  int left=PLAYER_BAR+4;
  return (SDL_Rect){left,rate.y,rate.x-PLAYER_BAR-PLAYER_TIME_WIDTH-left,PLAYER_BAR};
}

/* Flat colors go straight into the premultiplied video overlay. */
static SDL_Color player_ink(const RFUIContext *ui,SDL_Color c)
{
  int a=255-ui->texture_fade;
  return (SDL_Color){c.r*a/255,c.g*a/255,c.b*a/255,c.a*a/255};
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
  const RFTheme *t=pass->paint->theme;
  rf_fill(app->renderer,(SDL_Rect){r.x,mid-2,r.w,4},player_ink(pass->paint,(SDL_Color){112,112,112,255}));
  if (progress) rf_fill(app->renderer,(SDL_Rect){r.x,mid-2,progress,4},player_ink(pass->paint,t->brass));
  if (v->can_seek) rf_icon(&app->ui,RF_ICON_DOT,r.x+progress,mid,t->brass);
  if (v->entry) {
    char remaining[32];
    if (v->duration_ms>0 && pos>=0) {
      remaining[0]='-';
      media_time(remaining+1,sizeof remaining-1,SDL_max(0,v->duration_ms-pos));
    } else strcpy(remaining,"—");
    rf_center_label(&app->ui,(SDL_Rect){r.x+r.w+4,r.y,PLAYER_TIME_WIDTH-4,r.h},remaining,12,t->dim);
  }
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static int player_podcast_picture(App *app,const RFMediaSessionView *v,int request)
{
  if (!v->entry || !v->entry->label.artwork.id[0]) return -1;
  RFPodEpisode episode={0};
  sqlite3_snprintf(sizeof episode.artwork,episode.artwork,"%s",v->entry->label.artwork.id);
  int slot=podcast_picture_part(app,v->entry->label.item.id,&episode,request,-1);
  if (slot<0 && !request)
    slot=podcast_picture_part(app,v->entry->label.item.id,&episode,0,RF_POD_PREVIEW);
  return slot;
}

static SDL_Texture *player_artwork(App *app,const RFMediaSessionView *v)
{
  if (v->podcast) {
    int slot=player_podcast_picture(app,v,0);
    return slot<0 ? NULL : app->media_tex[slot];
  }
  const RFMediaKey *key=&v->entry->label.artwork;
  for (size_t i=0;key->id[0] && i<SDL_arraysize(app->media_art);i++)
    if (rf_media_ui_key_equal(&app->media_art[i].key,key)) return app->media_art[i].texture;
  return NULL;
}

static void player_audio(App *app,SDL_Rect stage,const RFMediaSessionView *v)
{
  const RFTheme *t=app->ui.theme;
  const RFMediaLabel *label=&v->entry->label;
  const char *status=media_playback(v->state);
  if (v->state==RF_MEDIA_SESSION_FAILED) status=media_error(v->error);
  else if (v->error==RF_MEDIA_DENIED) status="Tap Play to start";
  else if (v->error<0 && v->error!=v->checkpoint_error) status=media_error(v->error);
  SDL_Texture *art=player_artwork(app,v);
  int w=0,h=0,available=SDL_min(stage.h-120,240);
  int mid=stage.y+stage.h/2;
  if (available>=48 && art && SDL_QueryTexture(art,NULL,NULL,&w,&h)==0 && w>0 && h>0) {
    double scale=fmin((double)available/h,(double)(stage.w-40)/w);
    w=(int)(w*scale); h=(int)(h*scale);
    mid=stage.y+(stage.h+h-36)/2;
    SDL_Rect box={(stage.w-w)/2,mid-h-38,w,h};
    SDL_RenderCopy(app->renderer,art,NULL,&box);
  } else if (stage.h>=120) rf_icon(&app->ui,RF_ICON_HEADPHONES,stage.w/2,mid-40,t->brass);
  rf_center_label(&app->ui,(SDL_Rect){16,mid-26,stage.w-32,30},
    label->title[0] ? label->title : "Untitled",20,t->ink);
  rf_center_label(&app->ui,(SDL_Rect){16,mid+4,stage.w-32,24},label->channel,14,t->dim);
  rf_center_label(&app->ui,(SDL_Rect){16,mid+28,stage.w-32,24},status,14,t->ink);
  if (v->checkpoint_error<0)
    rf_center_label(&app->ui,(SDL_Rect){16,mid+52,stage.w-32,24},"Saving progress · Keep HELM open",12,t->dim);
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

static void player_controls(App *app,RFControls *pass)
{
  RFMediaSessionView v=player_view(app);
  int video=player_video(&v), playing=v.state==RF_MEDIA_PLAYING;
  int hidden=video && (pass->paint ? app->player.fade_ms==PLAYER_FADE_MS : app->player.hidden);
  int w=app->viewport_w,h=app->height,bar=hidden ? 0 : PLAYER_BAR;
  if (app->player.rate_open && !pass->paint) { player_rate_menu(app,pass,v.rate); return; }
  SDL_Rect stage={0,bar,w,h-2*bar};
  if (pass->paint) {
    /* Write premultiplied black directly, not blended over the opaque app.
     * The compositor supplies the video beneath both bars and the stage. */
    SDL_BlendMode previous=SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(app->renderer,&previous);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_NONE);
    const RFTheme *t=pass->paint->theme;
    rf_fill(app->renderer,stage,video ? (SDL_Color){0,0,0,0} : t->soot);
    if (bar) {
      SDL_Color chrome=t->plate, edge=t->edge;
      if (video) {
        pass->paint->texture_fade=(Uint8)rf_motion_player_fade(app->player.fade_ms);
        chrome=player_ink(pass->paint,(SDL_Color){0,0,0,178});
        edge=player_ink(pass->paint,(SDL_Color){66,66,66,205});
      }
      rf_fill(app->renderer,(SDL_Rect){0,0,w,bar},chrome);
      rf_fill(app->renderer,(SDL_Rect){0,h-bar,w,bar},chrome);
      rf_fill(app->renderer,(SDL_Rect){0,bar-1,w,1},edge);
      rf_fill(app->renderer,(SDL_Rect){0,h-bar,w,1},edge);
    }
    SDL_SetRenderDrawBlendMode(app->renderer,previous);
    if (v.entry && !video && (v.podcast || v.audio_only || !strncmp(v.entry->copy.mime,"audio/",6))) player_audio(app,stage,&v);
    else if (!v.entry || v.state==RF_MEDIA_SESSION_FAILED)
      rf_empty_state(&app->ui,stage,RF_ICON_VIDEO_SLASH,!v.entry ?
        (app->media_player_error<0 ? media_error(app->media_player_error) : "Nothing playing") : "Unable to play this item");
    else if (!video) rf_empty_state(&app->ui,stage,RF_ICON_HEADPHONES,"Audio Only");
  }
  if (video && playing) rf_control(pass,(RFControl){.id=ELEM_PLAYER_VIDEO,.style=RF_CUSTOM,
    .frame=stage,.title=bar ? "Hide controls" : "Show controls"});
  if (!bar) return;
  if (pass->paint && video) {
    const char *title=v.entry ? v.entry->label.title : "";
    if (v.state==RF_MEDIA_LOADING) title="Loading…";
    else if (v.state==RF_MEDIA_SESSION_INTERRUPTED) title="Playback interrupted";
    else if (v.error==RF_MEDIA_DENIED) title="Tap Play to start";
    else if (v.error<0 && v.error!=app->media_observation) title=media_error(v.error);
    else if (v.entry && app->media_observation<0) title="REC progress not accepted";
    if (*title) rf_center_label(&app->ui,(SDL_Rect){2*bar,0,w-2*bar-72,bar},title,15,pass->paint->theme->ink);
  }
  int available=v.entry && v.state!=RF_MEDIA_LOADING;
  if (v.entry && !strncmp(v.entry->copy.mime,"video/",6))
    player_button(pass,ELEM_PLAYER_AUDIO,0,0,RF_ICON_HEADPHONES,v.audio_only ? "Show video" : "Audio Only",
      available && v.state!=RF_MEDIA_SESSION_FAILED && v.state!=RF_MEDIA_SESSION_COMPLETE,v.audio_only);
  if (video) player_button(pass,ELEM_PLAYER_SCALE,bar,0,
    v.fill ? RF_ICON_SCALE_FIT : RF_ICON_SCALE_FILL,v.fill ? "Scale Fit" : "Scale Fill",
    available && v.state!=RF_MEDIA_SESSION_COMPLETE,0);
  rf_header_action(pass,ELEM_PLAYER_DONE,(SDL_Rect){w-72,0,72,bar},"Done",0);
  if (v.entry) {
    char rate[24];
    snprintf(rate,sizeof rate,"%g×",v.rate);
    rf_header_action(pass,ELEM_PLAYER_RATE,player_rate_box(app),rate,
      v.state!=RF_MEDIA_PLAYING && v.state!=RF_MEDIA_SESSION_PAUSED);
  }
  int skip=rf_media_long(v.duration_ms);
  player_button(pass,ELEM_PLAYER_PREV,0,h-bar,skip ? RF_ICON_ROTATE_LEFT : RF_ICON_BACKWARD_FAST,
    skip ? "Back 30 seconds" : v.can_seek && v.position_ms>RF_MEDIA_RESTART_MS ? "Restart item" : "Previous item",v.can_prev,0);
  player_button(pass,ELEM_PLAYER_NEXT,player_rate_box(app).x-bar,h-bar,skip ? RF_ICON_ROTATE_RIGHT : RF_ICON_FORWARD_FAST,
    skip ? "Forward 60 seconds" : "Next item",v.can_next,0);
  player_timeline(app,pass,&v);
  int pause=playing || (v.podcast && v.state==RF_MEDIA_SESSION_INTERRUPTED);
  player_button(pass,ELEM_PLAYER_TOGGLE,w-bar,h-bar,pause ? RF_ICON_PAUSE : RF_ICON_PLAY,
    playing ? "Pause" : pause ? "Stay paused" : v.state==RF_MEDIA_SESSION_FAILED ? "Retry playback" :
    v.state==RF_MEDIA_SESSION_COMPLETE ? "Replay" : v.podcast && v.position_ms>0 ? "Resume" : "Play",available,0);
  if (pass->paint) pass->paint->texture_fade=0;
  if (app->player.rate_open) player_rate_menu(app,pass,v.rate);
}

static void player_activate(App *app,int id)
{
  RFMediaSessionView v=player_view(app);
  RFMediaCommand c={0};
  if (app->player.rate_open) {
    int index=id-ELEM_PLAYER_RATE_OPTION;
    app->player.rate_open=0;
    app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
    app->dirty=1;
    if (index>=0 && index<PLAYER_RATES && v.rate!=(index+2)*.25)
      media_command(app,(RFMediaCommand){.kind=RF_MEDIA_RATE,.rate=(index+2)*.25});
    return;
  }
  switch (id) {
    case ELEM_PLAYER_DONE: dismiss_presentation(app,id,SDL_GetTicks()); return;
    case ELEM_PLAYER_SCALE: c.kind=RF_MEDIA_FILL; c.enabled=!v.fill; break;
    case ELEM_PLAYER_AUDIO: c.kind=RF_MEDIA_AUDIO_ONLY; c.enabled=!v.audio_only; break;
    case ELEM_PLAYER_PREV: c.kind=RF_MEDIA_PREV; break;
    case ELEM_PLAYER_NEXT: c.kind=RF_MEDIA_NEXT; break;
    case ELEM_PLAYER_RATE:
      app->player.rate_focus=SDL_max(0,SDL_min(PLAYER_RATES-1,(int)round(v.rate*4)-2));
      app->player.rate_open=app->dirty=1;
      return;
    case ELEM_PLAYER_TOGGLE:
      c.kind=v.state==RF_MEDIA_PLAYING || (v.podcast && v.state==RF_MEDIA_SESSION_INTERRUPTED) ?
        RF_MEDIA_PAUSE : RF_MEDIA_PLAY;
      break;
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
      player_hide_controls(app,!app->player.hidden,now);
      if (app->player.last_tap && now-app->player.last_tap<300 &&
          abs(x-app->player.tap_x)<24 && abs(y-app->player.tap_y)<24) {
        app->player.last_tap=0;
        player_activate(app,ELEM_PLAYER_SCALE);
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
  if (app->player.rate_open) {
    if (key==SDLK_ESCAPE) player_activate(app,ELEM_LIST_DISMISS);
    else if (key==SDLK_RETURN || key==SDLK_KP_ENTER) player_activate(app,ELEM_PLAYER_RATE_OPTION+app->player.rate_focus);
    else if (key==SDLK_UP || key==SDLK_DOWN) {
      app->player.rate_focus=(app->player.rate_focus+PLAYER_RATES+(key==SDLK_UP ? -1 : 1))%PLAYER_RATES;
      app->dirty=1;
    }
    return;
  }
  if (key==SDLK_ESCAPE) { player_activate(app,ELEM_PLAYER_DONE); return; }
  player_hide_controls(app,0,SDL_GetTicks());
  app->player.hide_at=SDL_GetTicks()+PLAYER_HIDE_MS;
  app->dirty=1;
  RFControls hit={.find_id=key==SDLK_SPACE ? ELEM_PLAYER_TOGGLE :
    key==SDLK_LEFT ? ELEM_PLAYER_PREV : key==SDLK_RIGHT ? ELEM_PLAYER_NEXT : 0};
  if (!hit.find_id) return;
  player_controls(app,&hit);
  if (hit.result) player_activate(app,hit.result);
}
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, scope=range_end)
