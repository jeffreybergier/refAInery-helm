#ifndef RF_FLOOR_PANEL_H
#define RF_FLOOR_PANEL_H
/* A bounded window over committed operator rows. The same control tree is
 * used for SDL input and paint on both clients. */
enum { FLOOR_STRIDE=82 };
static int floor_tabs(const Pane *p)
{
  int s=p->panel.section;
  return !p->request_only && !p->card_owner[0] &&
    (s==FLOOR_INFO || s==FLOOR_RUN || s==FLOOR_LIVE || s==FLOOR_DELEGATES || s==FLOOR_BRANCHES);
}
static SDL_Rect floor_body(const App *app)
{
  const Pane *p=app->pane;
  int top=NAV_BAR_H+4+44*floor_tabs(p);
  int foot=p->panel.section==FLOOR_CONFIG || (p->panel.section==FLOOR_INFO && !*p->card_owner);
  return (SDL_Rect){0,top,app->width,SDL_max(1,app->height-top-48*foot)};
}
static int floor_capacity(const App *app)
{ return SDL_max(1,SDL_min(FLOOR_WINDOW-1,floor_body(app).h/FLOOR_STRIDE)); }
static void floor_reload(App *app)
{
  Pane *p=app->pane;
  RFFloorPanel *panel=&p->panel;
  const char *owner=*p->card_owner ? p->card_owner : panel->section==FLOOR_CONFIG ? "" :
    panel->section==FLOOR_LIVE ? p->request_id :
    p->stats_open && *p->stats_key && (panel->section==FLOOR_COMBINED || panel->section==FLOOR_USAGE) ? p->stats_key : p->thread;
  rf_floor_lines(&app->store,owner,panel);
  int end=SDL_max(0,panel->total-floor_capacity(app));
  if (panel->first>end) { panel->first=end; rf_floor_lines(&app->store,owner,panel); }
}
static void floor_tab(RFControls *pass,int id,int x,int y,int width,const char *title,int selected,int disabled)
{
  floor_chip(pass,(RFControl){.id=id,.frame={x+2,y,width-4,38},.title=title,
    .selected=selected,.disabled=disabled},12,CHIP_TAB);
}
static void floor_panel(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  RFFloorPanel *panel=&p->panel;
  int s=panel->section,w=app->width,h=app->height;
  const RFTheme *theme=app->theme;
  static const char *const names[]={"","Session Details","Request State","Agent Progress","Manage FLOOR",
    "Agent Usage","Combined Usage","Agent Responses","Branches","Delegations"};
  if (pass->paint) rf_fill(app->renderer,(SDL_Rect){0,0,w,h},theme->soot);
  const char *event=panel->count && !panel->pending && !panel->failed && *panel->rows[0].title ?
    panel->rows[0].title : "Event Details";
  modal_header(app,pass,(SDL_Rect){0,0,w,h},*p->card_owner ? event : names[s],ELEM_F_DONE,0,0,NULL);
  if (panel->confirm) {
    if (pass->paint) rf_label(&app->ui,"Mark every FLOOR session as read? This includes hidden goals, subagents and Pi sessions.",
      18,NAV_BAR_H+22,w-36,5,RF_DETAIL);
    floor_tab(pass,ELEM_F_KEEP,8,h-54,w/2-8,"Cancel",0,0);
    floor_tab(pass,ELEM_F_CONFIRM,w/2,h-54,w/2-8,"Mark All Read",0,0);
    return;
  }
  if (floor_tabs(p)) {
    const char *labels[]={"View","Agent","Live","Links"};
    int sections[]={FLOOR_INFO,FLOOR_RUN,FLOOR_LIVE,FLOOR_DELEGATES};
    int count=p->session_managed ? 4 : 2;
    for (int i=0;i<count;i++) floor_tab(pass,ELEM_F_TAB+sections[i],i*w/count,NAV_BAR_H+3,w/count,
      labels[i],s==sections[i],i==2 && !p->request_id[0]);
  }
  if (s==FLOOR_CONFIG) {
    floor_tab(pass,ELEM_F_READ,6,h-44,w-12,"Mark All Read",0,panel->pending);
  } else if (s==FLOOR_INFO && !*p->card_owner) {
    floor_tab(pass,ELEM_F_ERRORS,0,h-44,w/3,p->access.hide_errors ? "Errors Off" : "Errors On",!p->access.hide_errors,p->tier_pending);
    floor_tab(pass,ELEM_F_USAGE,w/3,h-44,w/3,p->access.usage ? "All Usage" : "Auto Usage",p->access.usage,p->tier_pending);
    floor_tab(pass,ELEM_F_TAB+FLOOR_BRANCHES,2*w/3,h-44,w/3,"Branches",p->access.tip!=0,p->tier_pending);
  }
  SDL_Rect area=floor_body(app);
  if (!body_begin(app,pass,area)) return;
  if (pass->paint && (panel->failed || panel->pending || !panel->count)) {
    const char *msg=panel->pending ? "Loading…" : panel->failed ? "Unavailable. Close and try again." :
      s==FLOOR_INFO ? "Change the transcript below. Activity and Thinking always include errors. Auto usage follows the selected view." :
      s==FLOOR_DELEGATES ? "No linked delegations" : "No details available";
    rf_label(&app->ui,msg,16,area.y+16,w-32,4,RF_DETAIL);
  }
  for (int i=0;!panel->pending && !panel->failed && i<panel->count;i++) {
    RFFloorLine *row=&panel->rows[i];
    int y=area.y+i*FLOOR_STRIDE-p->presentation.touch.shift;
    if (y>=area.y+area.h) break;
    SDL_Rect b={0,y,w,FLOOR_STRIDE};
    RFState state=rf_control(pass,(RFControl){.id=ELEM_F_ROW+i,.frame=b,.style=RF_CUSTOM,.title=row->title,
      .disabled=!row->action});
    if (!pass->paint) continue;
    if (row->action && state!=RF_STATE_NORMAL) rf_fill(app->renderer,b,theme->plate);
    rf_label(&app->ui,row->title,16,y+6,w-36,1,row->action ? RF_ACCENT : RF_DETAIL_TITLE);
    rf_label(&app->ui,row->detail,16,y+28,w-38,3,RF_CAPTION);
    if (row->action) rf_label(&app->ui,"›",w-20,y+24,18,1,RF_ACCENT);
    rf_fill(app->renderer,(SDL_Rect){14,y+FLOOR_STRIDE-1,w-14,1},theme->edge);
  }
  if (pass->paint && panel->total>floor_capacity(app)) {
    int height=SDL_max(6,area.h*floor_capacity(app)/panel->total);
    rf_fill(app->renderer,(SDL_Rect){w-5,area.y+(area.h-height)*panel->first/(panel->total-floor_capacity(app)),3,height},theme->brass);
  }
  body_end(app,pass);
}
#endif
