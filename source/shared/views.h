#ifndef HELM_VIEWS_H
#define HELM_VIEWS_H

/* Private pane rendering. Input and painting share controls.h. */
static void wake_factory(App *app)
{
  app->factory_start = SDL_GetTicks();
  app->factory_moving = app->animate_feedback;
}

static void room_view(App *app, int i, double zoom)
{
  SDL_Rect box = card_box(app,i);
  if (box.h < 1) return;
  int tower = app->theme == &rf_after_hours;
  int side = tower || card_box(app,1).h < 140;
  RFState state = state_for(app,i ? ELEM_FLOOR : ELEM_MESS);
  int w = (int)fmin(box.w - (side ? 102 : 0), (box.h - (side ? 0 : 32))*1.62);
  int x = box.x + box.w/2 + (side ? 42 : 0);
  int y = box.y + box.h/2 - (side ? 0 : 16);
  if (state != RF_STATE_NORMAL) w += 8;
  /* With multiple panes the room stays usable beside its list. Ease the
   * selected diorama forward and back, rather than covering the strip. */
  if (app->multi && app->room_transition && app->entering &&
      i == (app->panes[LIST].module == RF_FLOOR))
    w += (int)(.11*w*sin(3.14159265*app->enter_t/ENTER_MAX));
  w = (int)(w*(1+1.7*zoom));
  int h = w*23/36;
  x += (int)((app->width/2-x)*zoom);
  y += (int)((app->height/2-y)*zoom);
  rf_factory_draw(&app->factory,app->renderer,app->theme,i,
                  (SDL_Rect){x-w/2,y-h/2,w,h},app->factory_phase);
  if (zoom > 0) return;
  int baseline = side ? y-20 : box.y+box.h-32;
  rf_label(&app->ui,i ? "FLOOR" : "MESS",22,baseline,86,1,
           state == RF_STATE_NORMAL ? RF_ROW_TITLE : RF_CARD_SMALL);
  rf_label(&app->ui,i ? "Sessions" : "Chats & Mail",side ? 22 : 112,
           baseline+(side ? 25 : 2),104,1,RF_CAPTION);
  if (!side) rf_icon(&app->ui,RF_ICON_NEXT,app->width-32,baseline+10,app->theme->brass);
}

static void home(App *app)
{
  int compact = app->height < 560;
  rf_label(&app->ui,"PLANT CONTROL",22,compact ? 6 : 18,160,1,RF_ACCENT);
  rf_label(&app->ui,"Foundry",21,compact ? 26 : 42,app->width-44,1,RF_LARGE_TITLE);
  for (int i=0;i<2;i++) room_view(app,i,0);
}

static void draw_feedback(App *app)
{
  if (app->pane->pop_id != ELEM_NONE && app->pane->screen != HOME &&
      app->pane->pop_id != ELEM_FINISH && app->pane->pop_id != ELEM_BACK) {
    SDL_Rect box = { 0, 0, 0, 0 };
    if (box_for(app, app->pane->pop_id, &box)) {
      int grow = app->pane->pop_age + 1;
      SDL_Rect ring = { box.x - grow, box.y - grow,
                        box.w + grow * 2, box.h + grow * 2 };
      rf_ring(app->renderer, ring, app->theme->brass,
              (Uint8)(110 * (POP_FRAMES - app->pane->pop_age) / POP_FRAMES));
    }
  }
  if (app->fade > 0) {
    SDL_Color veil = app->theme->soot;
    veil.a = (Uint8)(255 * app->fade / FADE_FRAMES);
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
    int left = app->multi ? 20 : 88;
    const Pane *column=&app->panes[v->depth];
    const char *heading = module_name(v->module);
    if (v->screen == LIST && v->module == RF_MESS) {
      heading=workspace_title(column->workspace);
      if (column->workspace==MAIL_LIST) heading=column->mail.folder_name;
      if (column->workspace==MAIL_READ && column->mail.draft)
        heading=column->mail.token[0] ? "Review" : column->mail.draft->forward ? "Forward" : "Reply";
      if (column->workspace==MAIL_FOLDERS) heading=column->mail.query.account;
    }
    int right=app->multi ? 58 : 12; /* Close stays on each desktop pane. */
    if (global_header(app)) right+=app->networked ? 92 : 46;
    rf_label(&app->ui,heading,left+dx,22,app->width-left-right,1,RF_NAV_TITLE);
  }
  RFControls pass = paint_pass(app, dx);
  if (!live) pass.pressed = pass.hover = ELEM_NONE;
  screen_controls(app, &pass, v->screen, v->module, live);
  if (v->screen == HOME) {
    home(app);
    return;
  }
  if (v->screen == DETAIL) rf_label(&app->ui, v->title ? v->title : "", 16 + dx, 77, app->width - 32, 1, RF_DETAIL_TITLE);
  {
    RowCtx rc = { app, v, !live };
    RFListModel model = make_model(&rc);
    rf_list_draw(v->lv, &model, app->renderer, theme, v->top,
                 app->width, v->height, dx, anim, exitp);
  }
}

static View live_view(App *app)
{
  View v;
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

static void draw_pane(App *app)
{
#ifdef RF_SYSTEM_TEST
  int column=depth_of(app,app->pane);
  rf_observe_pane(column, pane_x(app,column), app->width,
                  list_top(app), list_height(app), app->pane->lv.pos, app->pane->lv.bar);
#endif
  const RFTheme *theme = app->theme;
  SDL_Rect bounds = { 0, 0, app->width, app->height };
  rf_fill(app->renderer, bounds, theme->soot);
  if (app->pane->stats_open || app->pane->agents_open || app->pane->more_open) {
    RFControls overlay = paint_pass(app,0);
    modal_controls(app,&overlay);
    return;
  }
  int y = footer_top(app);
  rf_fill(app->renderer, (SDL_Rect){ 0, y, app->width, app->height - y }, theme->dark);
  if (app->slide > 0 && app->room_transition) {
    View live = live_view(app);
    int push = app->dir > 0;
    const View *list = push ? &live : &app->ghost.view;
    double t = (double)app->enter_t / (2*SLIDE_FRAMES);
    double z = push ? t : 1-t;
    if (z < .5) room_view(app,list->module == RF_FLOOR,2*z);
    else draw_screen(app,list,0,push ? (int)app->enter_t : -1,-1, push);
    SDL_Color veil = theme->soot;
    veil.a = (Uint8)(255*(1-fabs(2*z-1)));
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer,bounds,veil);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_NONE);
  } else if (app->slide > 0) {
    /* Push/pop: both screens move with a gentle ease. */
    double p = 1.0 - (double)app->slide / SLIDE_FRAMES;
    int off = (int)(ease(p) * app->width);
    draw_screen(app, &app->ghost.view, -app->dir * off, -1, p, 0);
    View live = live_view(app);
    draw_screen(app, &live, app->dir * (app->width - off), (int)app->enter_t, -1.0, 1);
  } else {
    View live = live_view(app);
    int entering = app->entering && live.depth == app->leaf;
    draw_screen(app, &live, 0, entering ? (int)app->enter_t : -1, -1.0, 1);
  }
  if (app->pane->screen != HOME) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    rf_list_bar(&app->pane->lv, &model, app->renderer, theme, list_top(app),
                app->width, list_height(app));
  }
  Pane *p=app->pane;
  const char *hint=NULL;
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    int health=p->module==RF_FLOOR ? app->sync.floor.state : app->sync.mess.state;
    if (p->screen==DETAIL && !p->request_only && !p->view_root[0] && !p->count && !p->pending_n &&
        health>0 && app->sync.history.state>0)
      rf_label(&app->ui,p->module==RF_MESS ? "No messages yet" : "Empty transcript",
               24,detail_top(app)+24,app->width-48,1,RF_NOTE_MUTED);
    if (p->screen==LIST && p->workspace==CHAT_LIST && !p->count && health>0)
      rf_label(&app->ui,sessions_mode(app) ? "No matching sessions" : "No conversations",
               24,list_top(app)+24,app->width-48,1,RF_NOTE_MUTED);
    if (p->screen==DETAIL && p->module==RF_MESS && (p->view_root[0] || !composer_allowed(app,p)))
      hint=p->view_root[0] ? "Thread · read only" : app->writable ?
        "Read only · sending unavailable in this chat" : "Read only · sending disabled for this profile";
    if (p->workspace==MAIL_READ && !mail_writable(app,p)) hint="Mail · read only";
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
  if (app->pane->reply_open && app->pane->screen == DETAIL) {
    rf_plate(app->renderer, reply_plate(), theme, RF_STATE_NORMAL);
    rf_label(&app->ui, "QUOTED MESSAGE", 28, 86, 300, 1, RF_PANEL_TITLE);
    rf_label(&app->ui, app->pane->reply_author, 28, 116, 304, 1, RF_SIGNAL);
    rf_label(&app->ui, app->pane->reply_body, 28, 142, 304, 6, RF_NOTE);
  }
  if (app->pane->picker_view) {
    rf_plate(app->renderer, picker_plate(app), theme, RF_STATE_NORMAL);
    int cap = picker_row_cap(app);
    if (app->pane->picker_view == 1) {
      rf_label(&app->ui, "LINE PACKS", 28, 76, 300, 1, RF_PANEL_TITLE);
      size_t n = app->pane->picker_packs_n < (size_t)cap
        ? app->pane->picker_packs_n : (size_t)cap;
      if (!n)
        rf_label(&app->ui, app->pane->picker_pack_total ? "Loading packs…"
                                          : "No packs available",
              28, PICKER_TOP, 304, 1, RF_NOTE_MUTED);
      for (size_t i = 0; i < n; ++i) {
        const RFPack *pack = &app->pane->picker_packs[i];
        char line[RF_TITLE_SIZE + 32];
        (void)snprintf(line, sizeof line, "%s%s", pack->name,
                       pack->imported ? "" : "  · not imported");
        rf_label(&app->ui, line, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 3, 296, 1, RF_NOTE);
        rf_label(&app->ui, pack->kind, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 21,
              296, 1, RF_FOOTNOTE);
      }
      if (app->pane->picker_pack_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->pane->picker_pack_total);
        rf_label(&app->ui, more, 28, picker_button_row(app) - 18, 300, 1, RF_FOOTNOTE);
      }
    } else {
      rf_label(&app->ui, app->pane->picker_kind[0] ? app->pane->picker_kind : "ASSETS", 28, 76,
            300, 1, RF_PANEL_TITLE);
      size_t n = app->pane->picker_assets_n < (size_t)cap
        ? app->pane->picker_assets_n : (size_t)cap;
      if (!n)
        rf_label(&app->ui, app->pane->picker_asset_total ? "Loading assets…" : "No assets",
              28, PICKER_TOP, 304, 1, RF_NOTE_MUTED);
      for (size_t i = 0; i < n; ++i) {
        int ty = PICKER_TOP + (int)i * PICKER_ROW_H;
        int thumb = -1;
        char event[RF_PACK_MEDIA_EVENT_SIZE];
        /* Only ready-state textures render: the key is the same one the
         * worker reap stored (parts.h media-key layout, pack event). */
        if (rf_pack_media_event_of(event, sizeof event, app->pane->picker_pack,
                                   app->pane->picker_assets[i].id) == 0) {
          char key[MEDIA_KEY_SIZE];
          (void)rf_media_key_of(key, sizeof key, app->pane->thread, event, 0);
          for (int c = 0; c < PICKER_MEDIA_CACHE; ++c)
            if (app->picker_tex[c] && !strcmp(app->picker_key[c], key)) {
              thumb = c;
              break;
            }
        }
        if (thumb >= 0) {
          /* 32px slot, aspect-fit, vertically centered in the row. */
          int tw = app->picker_w[thumb] * 32 /
                   (app->picker_h[thumb] ? app->picker_h[thumb] : 1);
          int th = 32;
          if (tw > 32) {
            tw = 32;
            th = app->picker_h[thumb] * 32 /
                 (app->picker_w[thumb] ? app->picker_w[thumb] : 1);
          }
          if (tw < 8) tw = 8;
          if (th < 8) th = 8;
          SDL_Rect dst = { 32, ty + 4 + (32 - th) / 2, tw, th };
          SDL_RenderCopy(app->renderer, app->picker_tex[thumb], NULL, &dst);
        }
        rf_label(&app->ui, app->pane->picker_assets[i].name, thumb >= 0 ? 72 : 32, ty + 11,
              thumb >= 0 ? 256 : 296, 1, RF_NOTE);
      }
      if (app->pane->picker_asset_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->pane->picker_asset_total);
        rf_label(&app->ui, more, 28, picker_button_row(app) - 18, 300, 1, RF_FOOTNOTE);
      }
    }
  }
  RFControls pass = paint_pass(app, 0);
  if (app->pane->tier_open) {
    rf_plate(app->renderer, (SDL_Rect){ 12, 22, app->width - 24, 278 }, theme, RF_STATE_NORMAL);
    rf_label(&app->ui, "TRANSCRIPT DETAIL", 28, 39, app->width - 56, 1, RF_PANEL_TITLE);
  }
  if (app->pane->reader.text) {
    rf_plate(app->renderer, (SDL_Rect){ 6, 6, app->width - 12, app->height - 12 }, theme, RF_STATE_NORMAL);
    (void)reader_page(&app->pane->reader, app->width, app->height, &app->ui);
  }
  modal_controls(app, &pass);
  draw_feedback(app);
}

#endif
