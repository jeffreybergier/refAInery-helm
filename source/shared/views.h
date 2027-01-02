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
    w += (int)(w * rf_motion_room_pulse(rf_motion_phase(app->enter_ms,RF_PULSE_PHASES)));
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
  if (!app->networked)
    rf_label(&app->ui,"PREVIEW · SYNTHETIC · LOCAL ONLY",72,compact ? 8 : 20,app->width-132,1,RF_FOOTER);
  rf_wordmark(&app->ui,21,compact ? 26 : 42);
  /* Only the public atlas is reused; live chrome and overlays still draw. */
  int snapshot = app->factory_reveal || app_layer(app) || (app->slide && app->dir > 0);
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

/* The removed row is not part of the list model. Paint it only in the
 * diminishing gap so it can never cover or intercept another message. */
static void draw_removed_send(App *app,const View *v,const RFListView *shown,int dx)
{
  const ChatMotion *m=&app->pane->motion;
  int y=v->top+rf_list_y(shown,m->removed_row,CHAT_ESTIMATE)-(int)shown->pos-m->closing;
  SDL_Rect gap={0,y,app->width,m->closing},area={0,v->top,app->width,v->height},clip;
  if (!SDL_IntersectRect(&gap,&area,&clip)) return;
  RFListView one={.measured=1,.bubble={m->removed_width},.offset={0,m->removed_height},.date={m->removed_date}};
  View ghost={.lv=&one,.module=v->module,.thread=v->thread,.pending_n=1,.rows={.pending=&m->removed,.pending_n=1}};
  RowCtx rc={app,&ghost,1};
  SDL_RenderSetClipRect(app->renderer,&clip);
  chat_draw(&rc,0,y,app->width,dx,app->theme);
  SDL_Color fade=app->theme->soot;
  fade.a=(Uint8)(255-255*m->closing/m->removed_height);
  SDL_BlendMode prior;
  SDL_GetRenderDrawBlendMode(app->renderer,&prior);
  SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
  rf_fill(app->renderer,clip,fade);
  SDL_SetRenderDrawBlendMode(app->renderer,prior);
  SDL_RenderSetClipRect(app->renderer,NULL);
}

/* Resolve against this column, not the focused leaf. No reads during paint. */
static const char *pane_heading(const App *app,const View *v,char caption[RF_TITLE_SIZE])
{
  const Pane *p=&app->panes[v->depth];
  caption[0]=0;
  if (v->screen==DETAIL) {
    if (v->module==RF_FLOOR && p->access.deadline) expiration_label(caption,p->access.deadline);
    if (v->title && *v->title) return v->title;
    return v->module==RF_FLOOR ? "Untitled Session" : "Conversation";
  }
#ifdef RF_NOC_CLIENT
  if (v->module==RF_BUNK) {
    strcpy(caption,p->bunk.date);
    return bunk_heading(&p->bunk);
  }
#endif
  if (v->module==RF_REC) {
    if (p->workspace==REC_SOURCES) return p->rec.podcast ? "Podcasts" : "News";
    if (p->workspace==REC_READER && !p->rec.present) return p->rec.podcast ? "Episode" : "Article";
    strcpy(caption,p->rec.publisher);
    return *p->title ? p->title : "REC";
  }
  if (floor_list(p) && *p->title) return p->title;
  if (v->module!=RF_MESS) return module_name(v->module);
  const RFMailView *m=&p->mail;
  if (p->workspace==MAIL_READ) {
    if (m->draft) {
      if (!m->status) strcpy(caption,p->title);
      return m->draft->forward ? "Forward" : "Reply";
    }
    if (!m->status && m->query.thread && m->members)
      snprintf(caption,RF_TITLE_SIZE,"%d of %d",m->query.thread,m->members);
  } else if (p->workspace==MAIL_LIST && v->depth>LIST) {
    int unread=mail_list_unread(p-1,&m->query);
    if (unread>0) snprintf(caption,RF_TITLE_SIZE,"%d unread",unread);
  }
  return workspace_title(p);
}

/* Back offsets individual screens. Push translates the entire viewport. */
static void draw_screen(App *app, const View *v, int dx, double exitp, int live)
{
  const RFTheme *theme = app->theme;
  /* Managed Statistics shares dashboard input and scrolling with Pi, but
   * travels horizontally with its own pane, including during a pop. */
  if (v->module==RF_FLOOR && v->depth==CHAT_DEPTH+1 && app->panes[v->depth].floor_destination==LINK_STATS) {
    Pane *saved=app->pane;
    app->pane=&app->panes[v->depth];
    SDL_Rect old;
    SDL_RenderGetViewport(app->renderer,&old);
    SDL_Rect shifted=old;
    shifted.x+=dx;
    SDL_RenderSetViewport(app->renderer,&shifted);
    RFControls stats=paint_pass(app,0);
    dashboard(app,&stats);
    SDL_RenderSetViewport(app->renderer,&old);
    app->pane=saved;
    return;
  }
  if (v->screen != HOME) {
    SDL_Rect box=heading_box(app);
    char caption[RF_TITLE_SIZE];
    const char *heading=pane_heading(app,v,caption);
    nav_heading(app,(SDL_Rect){dx,0,app->width,NAV_BAR_H},heading,box.x,app->width-box.x-box.w,caption);
  }
  RFControls pass = paint_pass(app, dx);
  if (!live) pass.pressed = pass.hover = ELEM_NONE;
  if (v->screen == HOME) {
    RFPresentation *layer=&app->panes[HOME].presentation;
    SDL_Rect previous;
    int pull=live && layer->touch.shift;
    if (pull) previous=layer_begin(app,layer,0);
    screen_controls(app,&pass,v->screen,v->module,live);
    home(app);
    if (pull) SDL_RenderSetViewport(app->renderer,&previous);
    return;
  }
  screen_controls(app, &pass, v->screen, v->module, live);
#ifdef RF_NOC_CLIENT
  /* On push the parent is still on the stack. Slide its calendar or
   * contacts toolbar with the rows, without copying any private data. */
  if (!live && v->module==RF_BUNK && v->depth<app->leaf)
    bunk_controls(app,&pass,&app->panes[v->depth],v->top,v->height);
#endif
  if (v->empty_message) {
    rf_empty_state(&app->ui,(SDL_Rect){dx,v->top-(int)v->lv->pos,app->width,v->height},v->empty_icon,v->empty_message);
    return;
  }
  {
    RowCtx rc = { app, v, !live };
    RFListModel model = make_model(&rc);
    RFListView shown;
    const RFListView *visible=live ? list_presented(app,&shown) : v->lv;
    if (live && app->pane->motion.closing) draw_removed_send(app,v,visible,dx);
    rf_list_draw(visible, &model, app->renderer, theme, v->top,
                 app->width, v->height, dx, exitp);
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
  if (p->floor_destination==LINK_STATS || p->screen!=DETAIL || p->request_only || p->view_root[0] || p->count || p->pending_n) return NULL;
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

static SDL_Rect toast_box(const App *app)
{
  int width=SDL_min(360,app->width-24), height=52;
  return (SDL_Rect){(app->width-width)/2,app->height*4/5-height/2,width,height};
}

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
  if (y<app->height && (app->pane->screen==LIST || !chat_composer(app->pane)))
    rf_fill(app->renderer,(SDL_Rect){0,y,app->width,1},theme->edge);
  if (app->slide > 0 && app->dir < 0 && app->room_transition) {
    const View *list = &app->ghost.view;
    double z = (double)app->slide / RF_ROOM_PHASES;
    if (z < .5) room_view(app,module_room(list->module),2*z,1);
    else draw_screen(app,list,0,-1,0);
    SDL_Color veil = theme->soot;
    veil.a = (Uint8)rf_motion_room_veil(z);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer,bounds,veil);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_NONE);
  } else if (app->slide > 0 && app->dir < 0) {
    double p = 1.0 - (double)app->slide / RF_SLIDE_PHASES;
    int off = (int)(rf_motion_slide(p) * app->width);
    /* On a private pop the discarded pane is already gone. Slide only
     * the restored parent, never an image of the private detail. */
    if (app->ghost.view.lv) draw_screen(app, &app->ghost.view, off, p, 0);
    View live = live_view(app);
    draw_screen(app, &live, off - app->width, -1, 1);
  } else {
    View live = live_view(app);
    draw_screen(app, &live, 0, -1, 1);
  }
  if (app->pane->screen != HOME) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    RFListView shown;
    const RFListView *list=list_presented(app,&shown);
    SDL_Rect bar=rf_list_bar(list,&model,list_top(app),app->width,list_height(app));
    if (bar.h) {
      SDL_Color tint=theme->ink;
      tint.a=(Uint8)list->bar;
      SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
      rf_round_fill(&app->ui,bar,tint,bar.w/2,0);
      SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_NONE);
    }
  }
  Pane *p=app->pane;
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    int health=p->module==RF_FLOOR ? app->sync.floor.state : app->sync.mess.state;
    const char *history=history_hint(app);
    if (history) rf_label(&app->ui,history,24,detail_top(app)+24-(int)p->lv.pos,app->width-48,2,RF_NOTE_MUTED);
    if (p->screen==LIST && p->workspace==CHAT_LIST && !p->count && health>0)
      rf_label(&app->ui,sessions_mode(app) ? "No matching sessions" : "No conversations",
               24,list_top(app)+24-(int)p->lv.pos,app->width-48,1,RF_NOTE_MUTED);
    if (p->module==RF_REC && p->screen==LIST && p->workspace!=REC_MEDIA) {
      if (subscription_hint(p))
        rf_label(&app->ui,p->rec.status,16,NAV_BAR_H+4,app->width-32,2,RF_NOTE_MUTED);
      else if (!p->count) rf_label(&app->ui,p->rec.podcast ? "No episodes here" : "No articles here",
        24,list_top(app)+24-(int)p->lv.pos,app->width-48,1,RF_NOTE_MUTED);
    }
  }
#endif
  if (p->notice && strcmp(p->toast,p->notice)) {
    snprintf(p->toast,sizeof p->toast,"%s",p->notice);
    p->toast_until=SDL_GetTicks()+4000;
  } else if (!p->notice) p->toast[0]=0;
  int layer=pane_layer(p);
  if (layer==PRESENT_STATS && p->floor_destination==LINK_STATS) {
    /* Already painted as a stack screen. */
  } else if (layer) {
    int dim=layer!=PRESENT_MENU && layer!=PRESENT_TEXT && layer!=PRESENT_STATS && layer!=PRESENT_PHOTO;
    SDL_Rect previous=layer_begin(app,&p->presentation,dim);
    RFControls pass=paint_pass(app,0);
    modal_controls(app,&pass);
    SDL_RenderSetViewport(app->renderer,&previous);
  } else if (p->pressed==ELEM_HEADING) {
    /* Hold the title to read it without narrowing it around the controls. */
    View current=live_view(app);
    char caption[RF_TITLE_SIZE];
    const char *title=pane_heading(app,&current,caption);
    int lines=0,limit=(app->height-NAV_BAR_H-16)/22;
    size_t len=strlen(title),off=0;
    while (off<len && lines<limit) {
      int used;
      size_t run=text_run(title+off,len-off,app->width-32,&used);
      off+=run;
      if (title[off]=='\n') ++off;
      else if (!run) break;
      ++lines;
    }
    if (lines>0) {
      surface(app,(SDL_Rect){6,NAV_BAR_H,app->width-12,lines*22+16},8,0);
      rf_text_draw(&app->ui,title,16,NAV_BAR_H+8,app->width-32,16,lines,1,theme->ink);
    }
  } else draw_feedback(app);
  const char *toast=p->copy_result;
  if (!toast && p->toast[0] && p->toast_until && !SDL_TICKS_PASSED(SDL_GetTicks(),p->toast_until))
    toast=p->toast;
  if (toast) rf_toast(&app->ui,toast_box(app),toast);
}

#endif
