#ifndef HELM_PRESENTATION_INPUT_H
#define HELM_PRESENTATION_INPUT_H

static int dismiss_id(const Pane *p)
{
  switch (pane_layer(p)) {
    case PRESENT_VIDEO: return ELEM_VIDEO_DISMISS;
    case PRESENT_CANCEL: return ELEM_KEEP;
    case PRESENT_TRASH: return ELEM_MAIL_CANCEL;
    case PRESENT_PHOTO: return ELEM_PHOTO_DONE;
    case PRESENT_GOAL: return p->list_menu ? ELEM_LIST_DISMISS : ELEM_GOAL_CANCEL;
    case PRESENT_MENU: return ELEM_LIST_DISMISS;
    case PRESENT_REPLY: return ELEM_REPLYCLOSE;
    case PRESENT_PACKS: return ELEM_PICKERCLOSE;
    case PRESENT_AGENTS: case PRESENT_ACTIONS: return ELEM_MENU_CLOSE;
    case PRESENT_TEXT: return p->mail.token[0] ? ELEM_MAIL_CANCEL : ELEM_CLOSE_TEXT;
    case PRESENT_STATS: return ELEM_STATCLOSE;
    default: return ELEM_NONE;
  }
}

/* Only safe dismissal can be deferred. Execute submissions synchronously
 * against a freshly validated target; never queue input across transitions. */
static void dismiss_presentation(App *app,int id,Uint32 now)
{
  RFPresentation *layer=app_layer(app) ? &app->overlay : &app->pane->presentation;
  if (layer->dismiss) return;
  if (!app_layer(app) && app->pane->goal_open) { activate_control(app,id); return; }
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
    *layer=(RFPresentation){.kind=kind,.start=now,.moving=kind && app->animate_feedback};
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
      if (kind==PRESENT_PACKS) picker_prefetch(app);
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
  Pane *p=app->pane;
  if (p->goal_open) {
    p->sheet_delta+=delta;
    int steps=p->sheet_delta/44;
    p->sheet_delta%=44;
    if (p->list_menu) p->menu_focus=SDL_max(0,SDL_min(menu_count(p)-1,p->menu_focus+steps));
    else {
      GoalLayout g=goal_layout(app);
      p->goal_first=SDL_max(0,SDL_min(g.rows-g.visible,g.first+steps));
    }
  } else if (p->reader.text) reader_scroll(&p->reader,app->width,reader_height(app),delta);
  else if (p->stats_open) stats_move(app,delta);
  else if (p->agents_open || p->picker_view) {
    int stride=p->agents_open ? RF_CELL_HEIGHT : picker_stride(app);
    p->sheet_delta+=delta;
    int rows=p->sheet_delta/stride;
    p->sheet_delta%=stride;
    if (!rows) return;
    if (p->agents_open) {
      p->agent_first=(int)fmax(0,fmin(p->agent_count-agent_capacity(app),p->agent_first+rows));
    } else {
      int assets=p->picker_view==2,cols=picker_columns(app);
      long total=assets ? p->picker_asset_total : p->picker_pack_total;
      long *first=assets ? &p->asset_first : &p->pack_first;
      long last=((total+cols-1)/cols)*cols-picker_row_cap(app);
      long next=(long)fmax(0,fmin(last,*first+(double)rows*cols));
      if (next!=*first) { *first=next; picker_refresh(app); }
    }
  }
  app->dirty=1;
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
    } else if (p->picker_view) picker_prefetch(app);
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
