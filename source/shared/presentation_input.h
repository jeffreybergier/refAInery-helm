#ifndef HELM_PRESENTATION_INPUT_H
#define HELM_PRESENTATION_INPUT_H

static int dismiss_id(const Pane *p)
{
  switch (pane_layer(p)) {
    case PRESENT_VIDEO: return ELEM_VIDEO_DISMISS;
    case PRESENT_FAILED_SEND: return ELEM_SEND_CANCEL;
    case PRESENT_READ_ALL: return ELEM_F_KEEP;
    case PRESENT_CANCEL: return ELEM_KEEP;
    case PRESENT_TRASH: return ELEM_MAIL_CANCEL;
    case PRESENT_PHOTO: return ELEM_PHOTO_DONE;
    case PRESENT_IMAGE_ACTION: return ELEM_IMAGE_CANCEL;
    case PRESENT_GOAL: return p->list_menu ? ELEM_LIST_DISMISS : ELEM_GOAL_CANCEL;
    case PRESENT_MENU: return ELEM_LIST_DISMISS;
    case PRESENT_REPLY: return ELEM_REPLYCLOSE;
    case PRESENT_PACKS: return ELEM_PICKERCLOSE;
    case PRESENT_ACTIONS: return pane_action_dismiss(p);
    case PRESENT_AGENTS: return ELEM_MENU_CLOSE;
    case PRESENT_TEXT: return p->mail.token[0] ? ELEM_MAIL_CANCEL : ELEM_CLOSE_TEXT;
    case PRESENT_STATS: return p->floor_destination==LINK_STATS ? ELEM_BACK : ELEM_STATCLOSE;
    case PRESENT_FLOOR: return ELEM_F_DONE;
    default: return ELEM_NONE;
  }
}

/* Only safe dismissal can be deferred. Execute submissions synchronously
 * against a freshly validated target; never queue input across transitions. */
static void dismiss_presentation(App *app,int id,Uint32 now)
{
  RFPresentation *layer=app_layer(app) ? &app->overlay : &app->pane->presentation;
  if (layer->dismiss) return;
  if (!app_layer(app) && (app->pane->goal_open || app->pane->stats_menu || app->pane->floor_destination==LINK_STATS)) { activate_control(app,id); return; }
  if (!app->animate_feedback || !layer->kind || layer->moving) {
    activate_control(app,id);
    return;
  }
  layer->start=now;
  layer->dismiss=id;
  layer->moving=app->dirty=1;
}

static void tick_presentation(App *app,RFPresentation *layer,int kind,Uint32 now)
{
  if (kind!=layer->kind) {
    int stack=kind==PRESENT_STATS && app->pane->floor_destination==LINK_STATS;
    *layer=(RFPresentation){.kind=kind,.start=now,.moving=kind && !stack && app->animate_feedback};
    app->dirty=1;
  }
  if (!layer->moving) return;
  unsigned duration=layer->resizing ? RF_RESIZE_MS : layer->dismiss ? RF_DISMISS_MS : RF_PRESENT_MS;
  double t=fmin(1.,(double)(now-layer->start)/duration);
  if (layer->resizing) {
    /* Change the sheet's height, not its viewport or the backdrop opacity. */
    layer->resize_remaining=1.-rf_motion_resize(t);
    app->dirty=1;
    if (t>=1.) {
      layer->moving=layer->resizing=0;
      if (kind==PRESENT_PACKS) picker_refresh(app);
    }
    return;
  }
  layer->offset=(int)round(app->height * rf_motion_modal_offset(t,layer->dismiss));
  app->dirty=1;
  if (t>=1.) {
    layer->moving=0;
    if (layer->dismiss) {
      int id=layer->dismiss;
      *layer=(RFPresentation){0};
      activate_control(app,id);
    }
  }
}

static void sheet_scroll(App *app,int delta)
{
  RFPresentation *layer=app_layer(app) ? &app->overlay : &app->pane->presentation;
  /* Wheel and keyboard already supply displacement, not flick velocity. */
  if (surface_id(app,layer)==PRESENT_TEXT) {
    layer->touch=(RFTouch){0};
    reader_scroll(&app->pane->reader,app->width,reader_height(app),delta);
    app->dirty=1;
    return;
  }
  surface_press(app,layer,0,SDL_GetTicks());
  RFTouch *t=&layer->touch;
  t->down=0;
  t->view.pos=fmax(0,fmin(t->limit,t->view.pos+delta));
  surface_apply(app,layer);
}

static void sheet_resize(App *app,int distance)
{
  Pane *p=app->pane;
  if (distance>36 && (!p->expanded || p->reply_open)) {
    dismiss_presentation(app,dismiss_id(p),SDL_GetTicks());
    return;
  }
  if (!p->reply_open) {
    int expand=distance ? distance<0 : !p->expanded;
    if (expand==p->expanded) return;
    p->expanded=expand;
    RFPresentation *layer=&p->presentation;
    if (app->animate_feedback && !layer->moving && layer->kind==pane_layer(p)) {
      layer->start=SDL_GetTicks();
      layer->moving=layer->resizing=1;
      layer->resize_remaining=1.;
    } else if (p->picker_view) picker_refresh(app);
  }
  app->dirty=1;
}

static void layer_key(App *app,SDL_Keycode key)
{
  Pane *p=app->pane;
  int global=app_layer(app);
  if (key==SDLK_ESCAPE) {
    if (!global && p->mail.pending) return;
    dismiss_presentation(app,global ? ELEM_SYNC_CLOSE : dismiss_id(p),SDL_GetTicks());
    return;
  }
  if (global || p->presentation.dismiss) return;
  if (p->tier_open || p->list_menu) {
    int count=menu_count(p);
    if (!count) return;
    if (key==SDLK_UP || key==SDLK_DOWN) {
      p->presentation.touch=(RFTouch){0};
      p->menu_focus=(p->menu_focus+count+(key==SDLK_UP ? -1 : 1))%count;
      app->dirty=1;
    } else if (key==SDLK_RETURN || key==SDLK_KP_ENTER) activate_control(app,menu_base(p)+p->menu_focus);
    else if (p->tier_open && key>=SDLK_1 && key<=SDLK_4) activate_control(app,ELEM_TIER1+key-SDLK_1);
    return;
  }
  int page=(int)fmax(44,reader_height(app)-96);
  if (key==SDLK_DOWN || key==SDLK_UP) sheet_scroll(app,key==SDLK_DOWN ? 84 : -84);
  if (key==SDLK_PAGEDOWN || key==SDLK_RIGHT) sheet_scroll(app,page);
  if (key==SDLK_PAGEUP || key==SDLK_LEFT) sheet_scroll(app,-page);
}
#endif
