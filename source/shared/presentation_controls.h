#ifndef HELM_PRESENTATION_CONTROLS_H
#define HELM_PRESENTATION_CONTROLS_H

static int menu_count(const Pane *p) { return p->tier_open ? 4 : p->goal_open ? goal_choice_count(p) : p->list_menu==ELEM_SCOPE ? 3 : 2; }
static int menu_base(const Pane *p) { return p->tier_open ? ELEM_TIER1 : p->goal_open ? ELEM_ROOT_OPTION : p->list_menu==ELEM_SCOPE ? ELEM_SCOPE_OPTION : ELEM_SORT_OPTION; }

/* Register the backdrop first; actionable rows take precedence. Blank space
 * inside a sheet consumes the tap without dismissing it. */
static void backdrop_width(App *app,RFControls *pass,SDL_Rect body,int cancel,int width)
{
  if (pass->paint || pass->find_id) return;
  if (pass->x<0 || pass->x>=width || pass->y<0 || pass->y>=app->height) return;
  if (pass->x<body.x || pass->x>=body.x+body.w || pass->y<body.y || pass->y>=body.y+body.h)
    pass->result=cancel;
}

static void backdrop(App *app,RFControls *pass,SDL_Rect body,int cancel)
{
  backdrop_width(app,pass,body,cancel,app->width);
}

typedef struct {
  const char *title;
  RFIcon icon;
  int id,checked,disabled,heading,separator,has_icon;
} RFMenuItem;
typedef struct {
  RFMenuItem *items;
  int count,focus,dismiss,fullscreen;
  enum { MENU_SINGLE, MENU_MULTIPLE, MENU_COMMAND } mode;
} RFMenu;

/* A multiple-choice consumer keeps its item array and re-presents after
 * each toggle. Commands do not change the check state. */
static int menu_choose(RFMenu *m,int index)
{
  if (index<0 || index>=m->count) return 0;
  RFMenuItem *item=&m->items[index];
  if (!item->id || item->disabled || item->heading) return 0;
  if (m->mode==MENU_MULTIPLE) item->checked=!item->checked;
  if (m->mode==MENU_SINGLE)
    for (int i=0;i<m->count;++i) m->items[i].checked=i==index;
  m->dismiss=m->mode!=MENU_MULTIPLE;
  return item->id;
}

static void choice_menu(App *app,RFControls *pass,SDL_Rect anchor,const RFMenu *menu,int preferred)
{
  if (menu->count<=0) return;
  int extent=menu->fullscreen ? app->viewport_w : app->width;
  int space=menu->fullscreen ? anchor.y-24 : app->height-24;
  /* A full-screen toolbar menu must expose every choice by touch, including
   * on short landscape displays where a single column cannot fit. */
  int columns=1,rows=menu->count;
  while (menu->fullscreen && rows>1 && rows*44>space) {
    ++columns;
    rows=(menu->count+columns-1)/columns;
  }
  int width=SDL_min(extent-16,preferred*columns);
  int stride=SDL_min(RF_CELL_HEIGHT,SDL_max(44,space/rows));
  int count=menu->fullscreen ? menu->count : SDL_min(menu->count,SDL_max(1,space/stride));
  int first=menu->focus<count ? 0 : SDL_min(menu->count-count,menu->focus-count+1);
  int height=SDL_min(rows,count)*stride+8;
  int x=SDL_max(8,SDL_min(anchor.x,extent-width-8));
  int y=anchor.y-height-6;
  if (y<8) y=(int)fmax(0,fmin(anchor.y+anchor.h+6,app->height-height));
  SDL_Rect body={x,y,width,height};
  backdrop_width(app,pass,body,ELEM_LIST_DISMISS,extent);
  if (pass->paint) surface(app,body,4,0);
  int cell_width=(width-8)/columns;
  RFTouch *t=&app->pane->presentation.touch;
  int shift=0;
  if (!menu->fullscreen && t->active && t->kind==PRESENT_MENU) {
    first=SDL_max(0,SDL_min(menu->count-count,t->shift/stride));
    shift=t->shift-first*stride;
  }
  if (!body_begin(app,pass,(SDL_Rect){x+4,y+4,width-8,height-8})) return;
  for (int i=0;i<count+(shift>0 && first+count<menu->count);++i) {
    SDL_Rect b={x+4+i/rows*cell_width,y+4+i%rows*stride-shift,cell_width,stride};
    const RFMenuItem *item=&menu->items[first+i];
    RFState state=rf_control(pass,(RFControl){.id=item->id,.title=item->title,.frame=b,.style=RF_CUSTOM,
      .disabled=item->disabled || item->heading,.selected=item->checked});
    if (!pass->paint) continue;
    rf_cell_draw(pass->paint,b,(RFCell){.style=RF_CELL_STANDARD,.title=item->title,
      .image=item->has_icon ? CELL_SYMBOL : CELL_NONE,.icon=item->icon,
      .disabled=item->disabled || item->heading,.divider=item->separator,
      .selected=first+i==menu->focus,.accessory=item->checked ? CELL_CHECK : CELL_PLAIN},state);
  }
  body_end(app,pass);
}

static void action_row(App *app,RFControls *pass,SDL_Rect b,int id,const char *title,int danger,int disabled)
{
  RFState state=rf_control(pass,(RFControl){.id=id,.title=title,.frame=b,.style=RF_CUSTOM,.disabled=disabled});
  if (!pass->paint) return;
  if (state!=RF_STATE_NORMAL) rf_fill(app->renderer,b,app->theme->edge);
  SDL_Color color=app->theme->brass;
  if (danger) color=app->theme==&rf_cleanroom ? (SDL_Color){182,36,56,255} : (SDL_Color){255,133,139,255};
  if (disabled) color=app->theme->dim;
  int inset=(int)fmax(6,(b.w-(int)strlen(title)*8)/2);
  rf_text_draw(&app->ui,title,b.x+inset,b.y+(b.h-20)/2,b.w-inset-3,15,1,1,color);
}

static void conversation_actions(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  int ids[6],n=0;
  if (!p->request_only) ids[n++]=ELEM_ORDER;
  ids[n++]=ELEM_F_DETAILS;
  if (app->networked) {
    if (!p->request_only) ids[n++]=ELEM_TOOL0;
    if (p->can_wrap) ids[n++]=ELEM_TOOL0+1;
    if (!p->request_only && (p->steer || p->access.steer)) ids[n++]=ELEM_TOOL0+4;
    if (p->can_cancel) ids[n++]=ELEM_TOOL0+2;
  }
  const char *titles[]={"Mark as read","Wrap up","Cancel goal","",p->steer ? "Exit steering" : "Steer agent"};
  int columns=app->height<110+n*46 && app->width>=420 ? 2 : 1;
  int rows=(n+columns-1)/columns;
  int stride=SDL_max(28,SDL_min(46,(app->height-106)/rows));
  int h=44+rows*stride, w=(int)fmin(380*columns,app->width-24);
  int bottom=app->multi ? chip_box(app,3).y-6 : app->height-12;
  if (bottom<h+60) bottom=app->height-6;
  SDL_Rect body={app->width-w-12,bottom-h-54,w,h};
  SDL_Rect cancel={body.x,bottom-46,w,46};
  backdrop(app,pass,(SDL_Rect){body.x,body.y,w,h+54},ELEM_MENU_CLOSE);
  if (pass->paint) {
    surface(app,body,4,0);
    surface(app,cancel,4,0);
    rf_label(&app->ui,"Conversation",body.x+w/2-48,body.y+12,140,1,RF_DETAIL);
  }
  for (int i=0;i<n;++i) {
    int id=ids[i];
    const char *title=id==ELEM_ORDER ? (p->newest ? "Newest first" : "Oldest first") :
      id==ELEM_F_DETAILS ? (p->request_only ? "Request state" : "Details & filters") : titles[id-ELEM_TOOL0];
    SDL_Rect row={body.x+3+i/rows*(w/columns),body.y+43+i%rows*stride,w/columns-6,stride-2};
    if (pass->paint) rf_fill(app->renderer,(SDL_Rect){row.x,row.y-1,row.w,1},app->theme->edge);
    action_row(app,pass,row,id,title,id==ELEM_TOOL0+2,0);
  }
  action_row(app,pass,cancel,ELEM_MENU_CLOSE,"Cancel",0,0);
}

static int trash_allowed(App *app)
{
  Pane *p=app->pane;
  const RFMailQuery *q=&p->mail.query,*target=&p->trash_target;
  return p->workspace==MAIL_READ && mail_writable(app,p) && !p->mail.pending && !p->mail.status &&
    !strcmp(q->account,target->account) && !strcmp(q->folder,target->folder) && !strcmp(q->key,target->key) &&
    mail_destination(app,"trash");
}

static void confirmation(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  int goal=p->cancel_armed;
  int enabled=goal ? p->can_cancel && p->request_id[0] && !strcmp(p->request_id,p->cancel_target) : trash_allowed(app);
  int w=(int)fmin(336,app->width-32),stack=w<300;
  int h=158+stack*46;
  SDL_Rect b={(app->width-w)/2,(app->height-h)/2,w,h};
  if (pass->paint) {
    surface(app,b,4,0);
    rf_label(&app->ui,goal ? "Cancel Goal?" : "Move to Trash?",b.x+w/2-66,b.y+15,w-24,1,RF_NAV_TITLE);
    rf_label(&app->ui,goal ? "This will interrupt the running goal." : "This message will move to the Trash mailbox.",b.x+16,b.y+50,w-32,2,RF_DETAIL);
    rf_fill(app->renderer,(SDL_Rect){b.x,b.y+106,w,1},app->theme->edge);
  }
  SDL_Rect row={b.x+4,b.y+108,stack ? w-8 : (w-8)/2,46};
  action_row(app,pass,row,goal ? ELEM_KEEP : ELEM_MAIL_CANCEL,goal ? "Keep Running" : "Cancel",0,0);
  if (stack) row.y+=46; else row.x+=row.w;
  action_row(app,pass,row,goal ? ELEM_CANCEL_GOAL : ELEM_MAIL_CONFIRM,goal ? "Cancel Goal" : "Move to Trash",1,!enabled);
}

static void sheet_header(App *app,RFControls *pass,const char *title,int done)
{
  SDL_Rect s=sheet_bounds(app);
  backdrop(app,pass,s,done);
  if (pass->paint) {
    surface(app,s,6,1);
    rf_fill(app->renderer,(SDL_Rect){s.x+s.w/2-20,s.y+7,40,4},app->theme->dim);
    int left=app->pane->picker_view==2 ? 92 : 16;
    rf_label(&app->ui,title,s.x+left,s.y+27,s.w-left-84,1,RF_PANEL_TITLE);
    rf_fill(app->renderer,(SDL_Rect){s.x,s.y+62,s.w,1},app->theme->edge);
  }
  rf_control(pass,(RFControl){.id=ELEM_GRAB,.style=RF_CUSTOM,.frame={s.x,s.y,s.w,60}});
  rf_header_action(pass,done,(SDL_Rect){s.x+s.w-80,s.y+15,72,44},"Done",0);
}

static void pack_sheet(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  int assets=p->picker_view==2;
  SDL_Rect s=sheet_bounds(app);
  sheet_header(app,pass,assets ? p->picker_kind : "LINE PACKS",ELEM_PICKERCLOSE);
  if (assets) {
    rf_header_link(pass,ELEM_PICKERBACK,(SDL_Rect){s.x+8,s.y+15,80,44},"Packs",0,1);
    if (!p->pack_scope[0] && !picker_pack_imported(app))
      rf_button(pass,ELEM_PICKERIMPORT,(SDL_Rect){s.x+16,s.y+s.h-52,s.w-32,44},"Import");
  }
  int shift=p->presentation.touch.shift;
  int cap=picker_row_cap(app), cols=picker_columns(app);
  if (!body_begin(app,pass,(SDL_Rect){s.x,s.y+66,s.w,cap/cols*picker_stride(app)})) return;
  size_t count=assets ? p->picker_assets_n : p->picker_packs_n;
  if (!count && pass->paint) {
    long total=assets ? p->picker_asset_total : p->picker_pack_total;
    rf_label(&app->ui,p->notice ? p->notice : total ? "Loading…" : assets ? "No assets" : "No packs available",
             s.x+16,s.y+80-shift,s.w-32,2,RF_NOTE_MUTED);
  }
  for (int i=0;i<cap+(shift>0 ? cols : 0) && (size_t)i<count;++i) {
    SDL_Rect b=picker_row_box(app,i);
    b.y-=shift;
    const char *name=assets ? p->picker_assets[i].name : p->picker_packs[i].name;
    RFState state=rf_control(pass,(RFControl){.id=ELEM_ROWS+i,.frame=b,.style=RF_CUSTOM,.title=name});
    if (!pass->paint) continue;
    if (!assets) {
      const RFPack *pack=&p->picker_packs[i];
      const char *subtitle=pack->imported ? pack->kind : !p->pack_scope[0] ? "Not imported" :
        !strcmp(pack->status,"retrying") ? "Retrying import" :
        !strcmp(pack->status,"unavailable") ? "Unavailable" : "Waiting for import";
      rf_cell_draw(pass->paint,b,(RFCell){.style=RF_CELL_SUBTITLE,.title=name,
        .accessory=(pack->imported || !p->pack_scope[0]) ? CELL_DISCLOSE : 0,.subtitle=subtitle},state);
      continue;
    }
    if (state!=RF_STATE_NORMAL) rf_fill(app->renderer,b,app->theme->edge);
#ifdef RF_NOC_CLIENT
    int thumb=pack_texture(app,p->thread,p->picker_pack,p->picker_assets[i].id,0);
    if (thumb>=0) {
      SDL_Rect dst=chat_fit((SDL_Rect){b.x+4,b.y,b.w-8,56},app->picker_w[thumb],app->picker_h[thumb]);
      SDL_RenderCopy(app->renderer,app->picker_tex[thumb],NULL,&dst);
    }
#endif
    rf_label(&app->ui,name,b.x+4,b.y+58,b.w-8,1,RF_FOOTNOTE);
  }
  body_end(app,pass);
}
#endif
