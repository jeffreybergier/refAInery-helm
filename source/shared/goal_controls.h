#ifndef RF_GOAL_CONTROLS_H
#define RF_GOAL_CONTROLS_H

static void goal_move(App *app,int delta)
{
  Pane *p=app->pane;
  GoalLayout g=goal_layout(app);
  p->goal_focus=SDL_max(0,SDL_min(g.rows-1,p->goal_focus+delta));
  if (p->goal_focus<g.first) p->goal_first=p->goal_focus;
  else if (p->goal_focus>=g.first+g.visible) p->goal_first=SDL_max(0,p->goal_focus-g.visible+1);
  app->dirty=1;
}

static void goal_controls(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  GoalLayout g=goal_layout(app);
  int w=app->width,menu=p->list_menu;
  SDL_Rect anchor=g.field;
  if (pass->paint) {
    rf_fill(app->renderer,(SDL_Rect){0,0,w,app->height},app->theme->dark);
    rf_center_label(&app->ui,(SDL_Rect){76,0,w-152,46},p->notice ? p->notice : "New Goal",p->notice ? 12 : 18,app->theme->ink);
  }
  if (!menu || pass->paint) {
    rf_header_action(pass,ELEM_GOAL_CANCEL,(SDL_Rect){4,0,76,44},"Cancel",0);
    if (p->writing) rf_header_action(pass,ELEM_GOAL_DONE,(SDL_Rect){w-72,0,68,44},"Done",0);
    const char *text=p->draft[0] ? p->draft : "Describe a new goal…";
#ifdef RF_PLATFORM_EDITOR
    if (p->writing) text="";
#endif
    rf_control(pass,(RFControl){.id=ELEM_COMPOSER,.frame=g.field,.title=text,.style=RF_FIELD,.placeholder=!p->draft[0]});
    if (pass->paint && !p->roots.count)
      rf_label(&app->ui,"Loading agents…",14,g.y,w-28,1,RF_NOTE);
    int shift=menu ? 0 : p->presentation.touch.shift;
    int visible=body_begin(app,pass,(SDL_Rect){0,g.y,w,g.visible*44});
    int end=SDL_min(g.rows,g.first+g.visible+(shift>0 && g.visible));
    if (visible && p->roots.count) for (int row=g.first;row<end;++row) {
      int id=goal_row_id(&g,row),values[RF_ROOT_LIMIT],current;
      const char *titles[RF_ROOT_LIMIT];
      if (!goal_choices(p,id,titles,values,&current)) continue;
      SDL_Rect b=goal_selector(app,&g,row);
      b.y-=shift;
      const char *name=row==0 ? "Agent" : row==1 ? "Priority" : row==2 ? "Time limit" : p->roots.roles[id-ELEM_LEVEL].name;
      if (pass->paint) {
        if (!menu && row==p->goal_focus) rf_fill(app->renderer,(SDL_Rect){5,b.y,3,b.h},app->theme->signal);
        if (row>=3) {
          rf_label(&app->ui,name,14,b.y+1,b.x-20,1,RF_DETAIL);
          rf_label(&app->ui,"Thinking",14,b.y+20,b.x-20,1,RF_FOOTNOTE);
        } else rf_label(&app->ui,name,14,b.y+10,b.x-20,1,RF_DETAIL);
      }
      rf_control(pass,(RFControl){.id=id,.frame=b,.style=RF_SELECTOR,.title=titles[current],.selected=menu==id});
    }
    body_end(app,pass);
    if (g.visible && g.visible<g.rows) {
      int y=g.submit.y-40;
      rf_header_action(pass,ELEM_GOAL_PREV,(SDL_Rect){12,y,94,36},"Previous",!g.first);
      rf_header_action(pass,ELEM_GOAL_NEXT,(SDL_Rect){w-106,y,94,36},"Next",g.first+g.visible==g.rows);
    }
    rf_control(pass,(RFControl){.id=ELEM_QUEUE,.frame=g.submit,.title="Submit Goal",.disabled=!compose_ready(app)});
  }
  if (menu) {
    for (int i=g.first;i<g.first+g.visible;++i) if (goal_row_id(&g,i)==menu) anchor=goal_selector(app,&g,i);
    RFMenuItem items[RF_ROOT_LIMIT];
    const char *titles[RF_ROOT_LIMIT]; int values[RF_ROOT_LIMIT],current;
    int count=goal_choices(p,menu,titles,values,&current);
    for (int i=0;i<count;++i) items[i]=(RFMenuItem){.id=ELEM_ROOT_OPTION+i,.title=titles[i],.checked=i==current};
    RFMenu choices={.items=items,.count=count,.focus=p->menu_focus,.mode=MENU_SINGLE};
    choice_menu(app,pass,anchor,&choices,210);
  }
}

static int goal_action(App *app,int id)
{
  Pane *p=app->pane;
  if (id==ELEM_NEW_GOAL && sessions_mode(app) && !p->search_on) {
    stop_text(app); p->notice=NULL; p->goal_open=app->dirty=1; p->goal_first=0; p->goal_focus=-1;
#ifdef RF_NOC_CLIENT
    (void)rf_store_roots(&app->store,&p->roots);
#endif
    return 1;
  }
  if (!p->goal_open) return 0;
  app->dirty=1;
  const char *titles[RF_ROOT_LIMIT]; int values[RF_ROOT_LIMIT],current;
  if (p->list_menu) {
    int menu=p->list_menu,i=id-ELEM_ROOT_OPTION;
    p->list_menu=0;
    if (i<0 || i>=goal_choices(p,menu,titles,values,&current)) return 1;
    if (menu==ELEM_ROOT) { p->roots.selected=i; p->goal_first=0; p->goal_focus=-1; }
    else if (menu==ELEM_PRIORITY) p->roots.priority=i;
    else if (menu==ELEM_BOUND) p->roots.bound=i;
    else p->roots.roles[menu-ELEM_LEVEL].level=values[i];
#ifdef RF_NOC_CLIENT
    p->notice=rf_goal_save(&app->store,&p->roots) ? NULL : "Settings not saved";
#endif
    return 1;
  }
  if (id==ELEM_GOAL_CANCEL || id==ELEM_GOAL_DONE) {
    stop_text(app); draft_flush(app);
    if (id==ELEM_GOAL_CANCEL) p->goal_open=0;
    return 1;
  }
  if (id==ELEM_GOAL_PREV || id==ELEM_GOAL_NEXT) {
    GoalLayout g=goal_layout(app);
    p->goal_first=SDL_max(0,SDL_min(g.rows-g.visible,g.first+(id==ELEM_GOAL_NEXT ? g.visible : -g.visible)));
    p->goal_focus=-1;
    return 1;
  }
  if (goal_choices(p,id,titles,values,&current)) {
    stop_text(app); p->list_menu=id; p->menu_focus=current; p->goal_focus=-1; return 1;
  }
  return id!=ELEM_COMPOSER && id!=ELEM_QUEUE;
}
#endif
