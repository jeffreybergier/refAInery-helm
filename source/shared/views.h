#ifndef HELM_VIEWS_H
#define HELM_VIEWS_H

/* Private pane rendering. Input and painting share controls.h. */
static void wake_factory(App *app)
{
  app->factory_start = SDL_GetTicks();
  app->factory_moving = app->animate_feedback;
}

static void room_view(App *app, int i, double zoom, int snapshot)
{
  SDL_Rect box = card_box(app,i);
  if (box.h < 1) return;
  static const char *const title[RF_ROOM_COUNT]={"MESS","FLOOR","REC","BUNK"};
  static const char *const caption[RF_ROOM_COUNT]={"Chats & Mail","Sessions","News & media","Contacts & dates"};
  int tower = app->theme == &rf_after_hours;
  int side = tower || card_box(app,1).h < 140;
  RFState state = state_for(app,room_element(i));
  int w = (int)fmin(box.w - (side ? 102 : 0), (box.h - (side ? 0 : 32))*1.55);
  int x = box.x + box.w/2 + (side ? 42 : 0);
  int y = box.y + box.h/2 - (side ? 0 : 16);
  if (state != RF_STATE_NORMAL) w += RF_ROOM_HOVER_GROW;
  /* With multiple panes the room stays usable beside its list. Ease the
   * selected diorama forward and back, rather than covering the strip. */
  if (app->multi && app->room_transition && app->entering &&
      i == module_room(app->panes[LIST].module))
    w += (int)(w * rf_motion_room_pulse(app->enter_t));
  w = (int)(w*(1+RF_ROOM_ZOOM_GAIN*zoom));
  int h = w*23/36;
  x += (int)((app->width/2-x)*zoom);
  y += (int)((app->height/2-y)*zoom);
  SDL_Rect dest = {x-w/2,y-h/2,w,h};
  if (snapshot) rf_factory_snapshot(&app->factory,app->renderer,app->theme,i,dest,app->factory_phase);
  else rf_factory_draw(&app->factory,app->renderer,app->theme,i,dest,app->factory_phase);
  if (zoom > 0) return;
  int baseline = side ? y-20 : box.y+box.h-32;
  rf_label(&app->ui,title[i],22,baseline,86,1,
           state == RF_STATE_NORMAL ? RF_ROW_TITLE : RF_CARD_SMALL);
  rf_label(&app->ui,caption[i],side ? 22 : 112,
           baseline+(side ? 25 : 2),104,1,RF_CAPTION);
  if (!side) rf_icon(&app->ui,RF_ICON_NEXT,app->width-32,baseline+10,app->theme->brass);
}

static void home(App *app)
{
  int compact = app->height < 560;
  rf_label(&app->ui,"HELM",22,compact ? 6 : 18,160,1,RF_ACCENT);
  rf_wordmark(&app->ui,21,compact ? 26 : 42);
  /* Only the public atlas is reused; live chrome and overlays still draw. */
  int snapshot = app->factory_reveal || app_layer(app);
  for (int i=0;i<room_count(app);i++) room_view(app,i,0,snapshot);
  app->factory_reveal=0;
}

static void draw_feedback(App *app)
{
  if (app->pane->pop_id != ELEM_NONE && app->pane->screen != HOME &&
      app->pane->pop_id != ELEM_FINISH && app->pane->pop_id != ELEM_BACK) {
    SDL_Rect box = { 0, 0, 0, 0 };
    if (box_for(app, app->pane->pop_id, &box)) {
      int grow = rf_motion_ring_growth(app->pane->pop_age);
      SDL_Rect ring = { box.x - grow, box.y - grow,
                        box.w + grow * 2, box.h + grow * 2 };
      rf_ring(app->renderer, ring, app->theme->brass,
              (Uint8)rf_motion_ring_alpha(app->pane->pop_age));
    }
  }
  if (app->fade > 0) {
    SDL_Color veil = app->theme->soot;
    veil.a = (Uint8)rf_motion_theme_alpha(app->fade);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer, (SDL_Rect){ 0, 0, app->width, app->height }, veil);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
  }
}

/* One screen view at horizontal offset dx. `anim` frames since entering
 * (staggered build-in), `exitp` slide-out progress, `live` draws the
 * interactive chrome (back tint, finish badge, composer state). */
static void draw_screen(App *app, const View *v, int dx, int anim,
                        double exitp, int live)
{
  const RFTheme *theme = app->theme;
  if (v->screen != HOME) {
    rf_fill(app->renderer, (SDL_Rect){dx, NAV_BAR_H-1, app->width, 1}, theme->edge);
    int left = app->multi ? 20 : back_box().w + 4;
    const Pane *column=&app->panes[v->depth];
    const char *heading = module_name(v->module);
    #ifdef RF_NOC_CLIENT
    if (v->module==RF_BUNK) heading=bunk_heading(&column->bunk);
#endif
    if (v->module==RF_REC) {
      if (column->workspace==REC_SOURCES && column->rec.podcast) heading="Podcasts";
      else if (column->workspace!=REC_SOURCES) heading=column->workspace==REC_READER ?
        (column->rec.podcast ? "Episode notes" : "Article") : column->title;
    }
    if (v->screen == LIST && v->module == RF_MESS) {
      heading=workspace_title(column->workspace);
      if (column->workspace==MAIL_LIST) heading=column->mail.folder_name;
      if (column->workspace==MAIL_READ && column->mail.query.thread)
        heading=column->mail.members ? column->title : "Thread";
      if (column->workspace==MAIL_READ && column->mail.cached_only && !column->mail.status &&
          !column->mail.query.thread) heading="Cached message";
      if (column->workspace==MAIL_READ && column->mail.draft)
        heading=column->mail.draft->forward ? "Forward" : "Reply";
      if (column->workspace==MAIL_FOLDERS) heading=column->mail.query.account;
    }
    int right=app->multi ? 58 : 12; /* Close stays on each desktop pane. */
    if (global_header(app)) right+=46*(1+!!app->networked+now_playing_visible(app));
    rf_label(&app->ui,heading,left+dx,9,app->width-left-right,1,RF_NAV_TITLE);
  }
  RFControls pass = paint_pass(app, dx);
  if (!live) pass.pressed = pass.hover = ELEM_NONE;
  screen_controls(app, &pass, v->screen, v->module, live);
  if (v->screen == HOME) {
    home(app);
    return;
  }
  if (v->screen == DETAIL) rf_label(&app->ui, v->title ? v->title : "", 16 + dx, NAV_BAR_H + 11, app->width - 32, 1, RF_DETAIL_TITLE);
  if (v->empty_message) {
    rf_empty_state(&app->ui,(SDL_Rect){dx,v->top,app->width,v->height},v->empty_icon,v->empty_message);
    return;
  }
  {
    RowCtx rc = { app, v, !live };
    RFListModel model = make_model(&rc);
    RFListView shown;
    rf_list_draw(live ? list_presented(app,&shown) : v->lv, &model, app->renderer, theme, v->top,
                 app->width, v->height, dx, anim, exitp);
  }
}

static View live_view(App *app)
{
  View v={0};
#ifdef RF_HELM_MEDIA
  if (app->pane->workspace==REC_MEDIA && app->pane->media && app->pane->media_route==LINK_REC_PLAYLIST) {
    v.empty_icon=RF_ICON_VIDEO_SLASH;
    v.empty_message=app->pane->media->empty_message;
  }
#endif
  v.screen = app->pane->screen;
  v.depth = depth_of(app,app->pane);
  v.module = app->pane->module;
  v.count = app->pane->count;
  v.pending_n = app->pane->pending_n;
  v.lv = &app->pane->lv;
  v.title = app->pane->title;
  v.thread = app->pane->thread;
  v.top = list_top(app);
  v.height = v.screen == LIST ? list_height(app) : area_height(app);
  v.rows = row_source(app);
  return v;
}

#ifdef RF_NOC_CLIENT
static const char *history_hint(const App *app)
{
  const Pane *p=app->pane;
  if (p->screen!=DETAIL || p->request_only || p->view_root[0] || p->count || p->pending_n) return NULL;
  int health=p->module==RF_FLOOR ? app->sync.floor.state : app->sync.mess.state;
  int history=app->sync.history.state;
  int chat=p->module==RF_MESS;
  if (app->sync.stopped) return "Sync stopped";
  if (history==RF_UNAUTHORIZED || health==RF_UNAUTHORIZED) return "Access denied";
  if (history<0 || (history==RF_CONNECTING && health<0))
    return chat ? "Messages unavailable · retrying" : "Transcript unavailable · retrying";
  if (history==RF_CONNECTING) return chat ? "Loading messages…" : "Loading transcript…";
  return chat ? "No messages yet" : "Empty transcript";
}
#endif

static void draw_pane(App *app)
{
#ifdef RF_SYSTEM_TEST
  int column=depth_of(app,app->pane);
  rf_observe_pane(column, pane_x(app,column), app->width,
                  list_top(app), list_height(app), list_display_pos(app), app->pane->lv.bar);
#endif
  const RFTheme *theme = app->theme;
  SDL_Rect bounds = { 0, 0, app->width, app->height };
  rf_fill(app->renderer, bounds, theme->soot);
  int y = footer_top(app);
  rf_fill(app->renderer, (SDL_Rect){ 0, y, app->width, app->height - y }, theme->dark);
  int row_phase = app->entering && app->enter_t < RF_ROW_WINDOW ? (int)app->enter_t : -1;
  if (app->slide > 0 && app->room_transition) {
    View live = live_view(app);
    int push = app->dir > 0;
    const View *list = push ? &live : &app->ghost.view;
    double t = (double)app->enter_t / RF_ROOM_PHASES;
    double z = push ? t : 1-t;
    if (z < .5) room_view(app,module_room(list->module),2*z,1);
    else draw_screen(app,list,0,push ? row_phase : -1,-1, push);
    SDL_Color veil = theme->soot;
    veil.a = (Uint8)rf_motion_room_veil(z);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer,bounds,veil);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_NONE);
  } else if (app->slide > 0) {
    /* Push/pop: both screens move with a gentle ease. */
    double p = 1.0 - (double)app->slide / RF_SLIDE_PHASES;
    int off = (int)(rf_motion_slide(p) * app->width);
    draw_screen(app, &app->ghost.view, -app->dir * off, -1, p, 0);
    View live = live_view(app);
    draw_screen(app, &live, app->dir * (app->width - off), row_phase, -1.0, 1);
  } else {
    View live = live_view(app);
    draw_screen(app, &live, 0, live.depth == app->leaf ? row_phase : -1, -1.0, 1);
  }
  if (app->pane->screen != HOME) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    RFListView shown;
    rf_list_bar(list_presented(app,&shown), &model, app->renderer, theme, list_top(app),
                app->width, list_height(app));
  }
  Pane *p=app->pane;
  const char *hint=NULL;
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    int health=p->module==RF_FLOOR ? app->sync.floor.state : app->sync.mess.state;
    const char *history=history_hint(app);
    if (history) rf_label(&app->ui,history,24,detail_top(app)+24,app->width-48,2,RF_NOTE_MUTED);
    if (p->screen==LIST && p->workspace==CHAT_LIST && !p->count && health>0)
      rf_label(&app->ui,sessions_mode(app) ? "No matching sessions" : "No conversations",
               24,list_top(app)+24,app->width-48,1,RF_NOTE_MUTED);
    if (p->screen==DETAIL && p->module==RF_MESS && (p->view_root[0] || !composer_allowed(app,p)))
      hint=p->view_root[0] ? "Thread · read only" : "Read only · sending unavailable in this chat";
    if (p->workspace==MAIL_READ && !mail_writable(app,p) && p->mail.status && !p->mail.query.thread)
      hint="Mail · read only";
#ifdef RF_HELM_MEDIA
    if (p->workspace==REC_MEDIA && p->media_route!=LINK_REC &&
        p->media_route!=LINK_REC_PLAYLIST) hint=media_connection(app);
#endif
    if (p->module==RF_REC && p->screen==LIST && p->workspace!=REC_MEDIA) {
      if (!p->count) rf_label(&app->ui,p->rec.podcast ? "No episodes here" : "No articles here",
        24,list_top(app)+24,app->width-48,1,RF_NOTE_MUTED);
      hint=app->sync.rec.state==RF_UNAUTHORIZED ? "REC access denied" :
        app->sync.rec_absent ? "REC not configured" :
        p->rec.pending ? (p->rec.podcast ? "Podcast changes pending" : "Reading state pending") :
        app->sync.rec.state<0 ? (p->rec.podcast ? "Offline · Cached episodes" : "Offline · Cached articles") :
        *p->rec.status ? p->rec.status : NULL;
    }
    if (p->module==RF_BUNK) hint=p->bunk.hint;
    if (p->mail.draft && !p->mail.token[0]) {
      const RFMailDraft *d=p->mail.draft;
      sqlite3_snprintf(sizeof p->notice_buf,p->notice_buf,"%sTo: %!.36s",d->quote[0] ? "Includes quote · " : "",d->fields[MAIL_TO]);
      hint=p->mail.field==MAIL_TO ? "To · separate addresses with commas" :
        p->mail.field==MAIL_SUBJECT ? "Subject" : p->notice_buf;
    }
  }
#endif
  if (tools_visible(app) && p->tier>=1 && p->tier<=4) {
    const char *tiers[]={"","Goal & reports","Conversation","Activity","Thinking"};
    snprintf(p->notice_buf,sizeof p->notice_buf,"%s%s",tiers[p->tier],
             p->steer ? " · Steering" : p->can_queue ? "" : " · Read only");
    hint=p->notice_buf;
  }
  if (!app->networked && p->screen==HOME) hint="PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
  if (hint) rf_label(&app->ui,hint,17,y+3,app->width-34,1,RF_FOOTER);
  if (p->notice && strcmp(p->toast,p->notice)) {
    snprintf(p->toast,sizeof p->toast,"%s",p->notice);
    p->toast_until=SDL_GetTicks()+4000;
  } else if (!p->notice) p->toast[0]=0;
  if (p->toast[0] && p->toast_until && !SDL_TICKS_PASSED(SDL_GetTicks(),p->toast_until)) {
    rf_plate(app->renderer,(SDL_Rect){10,y-46,app->width-20,44},theme,RF_STATE_NORMAL);
    rf_label(&app->ui,p->toast,18,y-41,app->width-36,2,RF_FOOTER);
  }
  int layer=pane_layer(p);
  if (layer) {
    int dim=layer!=PRESENT_MENU && layer!=PRESENT_TEXT && layer!=PRESENT_STATS && layer!=PRESENT_PHOTO;
    SDL_Rect previous=layer_begin(app,&p->presentation,dim);
    RFControls pass=paint_pass(app,0);
    modal_controls(app,&pass);
    SDL_RenderSetViewport(app->renderer,&previous);
  } else draw_feedback(app);
  if (p->copy_result) {
    SDL_Rect box={app->width/2-82,app->height-95,164,35};
    rf_plate(app->renderer,box,theme,RF_STATE_NORMAL);
    rf_center_label(&app->ui,box,p->copy_result,15,theme->ink);
  }
}

#endif
