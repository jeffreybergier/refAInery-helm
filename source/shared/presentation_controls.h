#ifndef HELM_PRESENTATION_CONTROLS_H
#define HELM_PRESENTATION_CONTROLS_H

static int menu_count(const Pane *p) { return p->goal_open ? goal_choice_count(p) : 4; }
static int menu_base(const Pane *p) { return p->tier_open ? ELEM_TIER1 : p->goal_open ? ELEM_ROOT_OPTION : ELEM_SORT_OPTION; }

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

/* Both sections share one keyboard focus sequence. On short screens put
 * them side by side rather than hiding a choice below the toolbar. */
static void floor_view_menu(App *a,RFControls *pass,const RFMenu *menu)
{
  SDL_Rect anchor=floor_view_button(a);
  int columns=anchor.y<250 ? 2 : 1;
  int w=SDL_min(a->width-16,columns==2 ? 400 : 224);
  int stride=SDL_min(48,(anchor.y-22-56/columns)/(4/columns));
  int section=28+2*stride,h=section*(2/columns)+8;
  int x=SDL_max(8,SDL_min(anchor.x+(anchor.w-w)/2,a->width-w-8));
  SDL_Rect body={x,anchor.y-h-6,w,h};
  backdrop(a,pass,body,ELEM_LIST_DISMISS);
  if (pass->paint) surface(a,body,6,0);
  for (int group=0;group<2;group++) {
    int width=(w-8)/columns;
    int left=x+4+(group%columns)*width,top=body.y+4+(group/columns)*section;
    if (pass->paint) rf_label(pass->paint,group ? "SHOW" : "SORT ORDER",left+16,top+6,width-24,1,RF_CAPTION);
    for (int i=0;i<2;i++) {
      int index=group*2+i;
      const RFMenuItem *choice=&menu->items[index];
      SDL_Rect box={left,top+28+i*stride,width,stride};
      RFState state=rf_control(pass,(RFControl){.id=choice->id,.frame=box,.style=RF_CUSTOM,
        .title=choice->title,.selected=choice->checked});
      if (pass->paint) rf_cell_draw(pass->paint,box,(RFCell){.style=RF_CELL_STANDARD,
        .title=choice->title,.accessory=choice->checked ? CELL_CHECK : CELL_PLAIN,
        .selected=menu->focus==index},state);
    }
  }
}

static void action_row(App *app,RFControls *pass,SDL_Rect b,int id,const char *title,int danger,int disabled)
{
  int checked=id==ELEM_ORDER_CURRENT;
  RFState state=rf_control(pass,(RFControl){.id=id,.title=title,.frame=b,.style=RF_CUSTOM,
    .disabled=disabled,.selected=checked});
  if (!pass->paint) return;
  if (state!=RF_STATE_NORMAL) rf_fill(app->renderer,b,app->theme->edge);
  SDL_Color color=app->theme->brass;
  if (danger) color=app->theme==&rf_cleanroom ? (SDL_Color){182,36,56,255} : (SDL_Color){255,133,139,255};
  if (disabled) color=app->theme->dim;
  if (app->pane->more_open) {
    if (checked) rf_icon(&app->ui,RF_ICON_CHECK,b.x+b.w-18,b.y+b.h/2,color);
    rf_center_label(&app->ui,b,title,15,color);
    return;
  }
  int inset=(int)fmax(6,(b.w-(int)strlen(title)*8)/2);
  rf_text_draw(&app->ui,title,b.x+inset,b.y+(b.h-20)/2,b.w-inset-3,15,1,1,color);
}

static void conversation_actions(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  int dropdown=floor_controls(app),ids[8],n=0;
  if (dropdown) {
    /* Fixed visual order. Only the alternate choice changes the timeline. */
    for (int i=0;i<2;i++) ids[n++]=i==p->newest ? ELEM_ORDER_CURRENT : ELEM_ORDER;
  } else if (!p->request_only) ids[n++]=ELEM_ORDER;
  ids[n++]=ELEM_F_DETAILS;
  if (app->networked) {
    if (!p->request_only) ids[n++]=ELEM_TOOL0;
    if (!p->request_only && p->access.retention) ids[n++]=ELEM_TOOL0+5;
    if (p->can_wrap) ids[n++]=ELEM_TOOL0+1;
    if (p->can_cancel) ids[n++]=ELEM_TOOL0+2;
  }
  const char *titles[]={"Mark as Read","Wrap Up","Cancel Goal","","",
    p->access.keep ? "Stop Keeping Forever" : "Keep Forever"};
  int columns=app->height<110+n*46 && app->width>=420 ? 2 : 1;
  int rows=(n+columns-1)/columns;
  int stride=SDL_max(28,SDL_min(46,(app->height-106)/rows));
  int h=44+rows*stride, w=(int)fmin(380*columns,app->width-24);
  int bottom=app->multi ? toolbar_box(app).y-6 : app->height-12;
  if (dropdown) bottom=SDL_min(app->height-6,NAV_BAR_H+24+34+6+h+54);
  if (bottom<h+60) bottom=app->height-6;
  SDL_Rect body={app->width-w-12,bottom-h-54,w,h};
  SDL_Rect cancel={body.x,bottom-46,w,46};
  backdrop(app,pass,(SDL_Rect){body.x,body.y,w,h+54},ELEM_MENU_CLOSE);
  if (pass->paint) {
    surface(app,body,4,0);
    surface(app,cancel,4,0);
    char expiry[40];
    const char *heading=p->access.deadline ? expiration_label(expiry,p->access.deadline) :
      p->access.keep ? "Kept Forever" : "Conversation";
    rf_center_label(&app->ui,(SDL_Rect){body.x,body.y,w,42},heading,14,app->theme->ink);
  }
  for (int i=0;i<n;++i) {
    int id=ids[i];
    const char *title=id==ELEM_ORDER || id==ELEM_ORDER_CURRENT ? floor_orders[dropdown ? i : !!p->newest] :
      id==ELEM_F_DETAILS ? (p->request_only ? "Request State" : "Details & Filters") : titles[id-ELEM_TOOL0];
    SDL_Rect row={body.x+3+i/rows*(w/columns),body.y+43+i%rows*stride,w/columns-6,stride-2};
    if (pass->paint) rf_fill(app->renderer,(SDL_Rect){row.x,row.y-1,row.w,1},app->theme->edge);
    action_row(app,pass,row,id,title,id==ELEM_TOOL0+2,0);
  }
  action_row(app,pass,cancel,ELEM_MENU_CLOSE,"Cancel",0,0);
}

static void failed_confirmation(App *app,RFControls *pass)
{
  int w=SDL_min(336,app->width-32),h=230;
  SDL_Rect box={(app->width-w)/2,(app->height-h)/2,w,h};
  if (pass->paint) {
    surface(app,box,6,0);
    rf_label(&app->ui,"Message Not Sent",box.x+16,box.y+14,w-32,1,RF_NAV_TITLE);
    rf_label(&app->ui,app->pane->failed_image ? "Photo rejected or expired. Delete the local copy?" : "Retry sending or delete the local copy?",box.x+16,box.y+44,w-32,2,RF_DETAIL);
    for (int i=0;i<3;i++) rf_fill(app->renderer,(SDL_Rect){box.x,box.y+86+46*i,w,1},app->theme->edge);
  }
  SDL_Rect row={box.x+4,box.y+87,w-8,45};
  action_row(app,pass,row,ELEM_SEND_RETRY,"Retry",0,app->pane->failed_image || !app->networked);
  row.y+=46;
  action_row(app,pass,row,ELEM_SEND_DELETE,"Delete",1,0);
  row.y+=46;
  action_row(app,pass,row,ELEM_SEND_CANCEL,"Cancel",0,0);
}

static int trash_allowed(App *app)
{
  Pane *p=app->pane;
  const RFMailQuery *q=&p->mail.query,*target=&p->trash_target;
  return p->workspace==MAIL_READ && mail_writable(app,p) && !p->mail.pending && !p->mail.status &&
    !strcmp(q->account,target->account) && !strcmp(q->folder,target->folder) && !strcmp(q->key,target->key) &&
    mail_destination(app,"trash");
}

static void floor_read_confirmation(App *app,RFControls *pass)
{
  int w=SDL_min(336,app->width-32),h=176;
  SDL_Rect box={(app->width-w)/2,(app->height-h)/2,w,h};
  backdrop(app,pass,box,ELEM_F_KEEP);
  if (pass->paint) {
    surface(app,box,6,0);
    rf_center_label(pass->paint,(SDL_Rect){box.x,box.y+10,w,30},"Mark All Read?",17,app->theme->ink);
    rf_label(pass->paint,"Mark every FLOOR session as read? This includes hidden goals, subagents and Pi sessions.",
      box.x+16,box.y+48,w-32,4,RF_DETAIL);
    rf_fill(app->renderer,(SDL_Rect){box.x,box.y+h-52,w,1},app->theme->edge);
  }
  SDL_Rect button={box.x+4,box.y+h-50,(w-8)/2,46};
  action_row(app,pass,button,ELEM_F_KEEP,"Cancel",0,0);
  button.x+=button.w;
  action_row(app,pass,button,ELEM_F_CONFIRM,"Mark All Read",0,0);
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
    int left=16;
    rf_label(&app->ui,title,s.x+left,s.y+27,s.w-left-84,1,RF_PANEL_TITLE);
    rf_fill(app->renderer,(SDL_Rect){s.x,s.y+62,s.w,1},app->theme->edge);
  }
  rf_control(pass,(RFControl){.id=ELEM_GRAB,.style=RF_CUSTOM,.frame={s.x,s.y,s.w,60}});
  rf_header_action(pass,done,(SDL_Rect){s.x+s.w-80,s.y+15,72,44},"Done",0);
}

static void pack_sheet(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  SDL_Rect s=sheet_bounds(app);
  sheet_header(app,pass,"LINE PACKS",ELEM_PICKERCLOSE);
  int half=(s.w-24)/2;
  for (int i=0;i<2;i++)
    rf_control(pass,(RFControl){.id=i ? ELEM_EMOJI_TAB : ELEM_STICKER_TAB,
      .frame={s.x+12+i*half,s.y+64,half-2,44},.style=RF_BUTTON,
      .title=i ? "Emoji" : "Stickers",.selected=p->picker_view==i+1});
  SDL_Rect body={s.x,s.y+PICKER_TOP,s.w,s.h-PICKER_TOP};
  if (!body_begin(app,pass,body)) return;
  int stride=picker_stride(app),cols=picker_columns(app),w=(s.w-24)/cols;
  int origin=body.y-p->presentation.touch.shift;
  if (!p->picker_packs_n && pass->paint)
    rf_label(&app->ui,p->notice ? p->notice : "No packs available",s.x+16,origin+12,s.w-32,2,RF_NOTE_MUTED);
  for (int i=0;i<p->picker_packs_n;i++) {
    const RFPack *pack=&p->picker_packs[i];
    int y=origin+(p->sections[i].start-p->pack_first)*stride;
    if (y+stride<=body.y || y>=body.y+body.h) continue;
    int manual=!pack->imported && !p->pack_scope[0];
    if (manual) rf_button(pass,ELEM_ROWS+RF_PAGE_MAX+i,(SDL_Rect){s.x+s.w-94,y,80,stride},"Import");
    if (!pass->paint) continue;
    rf_fill(app->renderer,(SDL_Rect){s.x+12,y,s.w-24,1},app->theme->edge);
    const char *status=pack->imported ? (p->sections[i].count ? NULL : "Loading…") :
      manual ? NULL : !strcmp(pack->status,"retrying") ? "Retrying" :
      !strcmp(pack->status,"unavailable") ? "Unavailable" : "Waiting";
    rf_label(&app->ui,pack->name,s.x+16,y+stride/2-8,s.w-32-(manual || status ? 100 : 0),1,RF_NOTE_MUTED);
    if (status) rf_label(&app->ui,status,s.x+s.w-108,y+stride/2-8,96,1,RF_FOOTNOTE);
  }
  for (size_t i=0;i<p->picker_assets_n;i++) {
    int section=p->asset_section[i], index=p->asset_index[i];
    int row=p->sections[section].start+1+2*(index/cols)-p->pack_first;
    SDL_Rect b={s.x+12+index%cols*w,origin+row*stride,w,2*stride};
    if (b.y+b.h<=body.y || b.y>=body.y+body.h) continue;
    const char *name=p->picker_assets[i].name;
    RFState state=rf_control(pass,(RFControl){.id=ELEM_ROWS+(int)i,.frame=b,.style=RF_CUSTOM,.title=name});
    if (!pass->paint) continue;
    if (state!=RF_STATE_NORMAL) rf_fill(app->renderer,b,app->theme->edge);
#ifdef RF_NOC_CLIENT
    int thumb=pack_texture(app,p->thread,p->picker_packs[section].id,p->picker_assets[i].id,0);
    if (thumb>=0) {
      SDL_Rect dst=chat_fit((SDL_Rect){b.x+4,b.y+4,b.w-8,b.h-8},app->picker_w[thumb],app->picker_h[thumb]);
      app->picker_tick[thumb]=++app->picker_clock;
      SDL_RenderCopy(app->renderer,app->picker_tex[thumb],NULL,&dst);
      continue;
    }
#endif
    rf_label(&app->ui,name,b.x+4,b.y+stride-8,b.w-8,1,RF_FOOTNOTE);
  }
  body_end(app,pass);
}
#endif
