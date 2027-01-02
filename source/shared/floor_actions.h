#ifndef RF_FLOOR_ACTIONS_H
#define RF_FLOOR_ACTIONS_H
static void floor_close(App *app)
{
  Pane *p=app->pane;
  p->panel.section=0;
  p->card_owner[0]=0;
  p->presentation.touch=(RFTouch){0};
  app->dirty=1;
}
static void floor_open(App *app,int section,int offset)
{
  Pane *p=app->pane;
  suspend_editor(app);
  p->more_open=0;
  p->presentation.touch=(RFTouch){0};
  RFFloorPanel *panel=&p->panel;
  panel->section=section;
  panel->first=panel->failed=panel->pending=0;
  panel->offset=offset;
  floor_reload(app);
#ifdef RF_NOC_CLIENT
  if (section==FLOOR_RESPONSES) {
    char value[32];
    snprintf(value,sizeof value,"%d",offset);
    panel->pending=rf_noc_worker_action(app->noc,"responses",p->thread,value);
    panel->failed=!panel->pending;
  }
#endif
  app->dirty=1;
}
static void floor_change(App *app,int tip,int hide,int usage)
{
  Pane *p=app->pane;
#ifdef RF_NOC_CLIENT
  if (p->tier_pending) return;
  char change[48];
  snprintf(change,sizeof change,"%d:%d:%d",tip,hide,usage);
  if (rf_noc_worker_action(app->noc,"floor-view",p->thread,change)) {
    p->tier_pending=p->tier;
    p->notice="Updating transcript…";
    floor_close(app);
  } else p->notice="Busy — try again";
#else
  (void)p; (void)tip; (void)hide; (void)usage;
#endif
}
static void floor_link(App *app,const char *key)
{
  Pane *p=app->pane;
  load_agents(app);
  for (int i=0;i<p->agent_count;i++) {
    const char *session=i ? p->smodel.children[p->agent_begin+i-1].key : p->smodel.units[p->agent_root].session_key;
    if (strcmp(key,session)) continue;
    floor_close(app);
    select_agent(app,i,1);
    return;
  }
  rf_session_clear(&p->smodel);
  p->notice="Agent transcript not synced";
}
static void goal_status_action(App *app,int id)
{
  Pane *p=app->pane;
  app->dirty=1;
  if (!*p->goal_action.selection) {
    size_t row=(size_t)(id-ELEM_STATUS_BASE);
    if (!sessions_mode(app) || row>=p->smodel.count) return;
    const RFUnit *u=&p->smodel.units[row];
    if (!goal_actionable(u)) return;
    char *cursor=p->goal_action.cursor;
    if (rf_store_cursor_get(&app->store,RF_FLOOR,cursor)!=SQLITE_OK || !*cursor || strlen(cursor)>52 ||
        cursor[strspn(cursor,"abcdef0123456789-:")] ||
        strcmp(cursor,p->list_cursor)) {
      p->notice="Session list changed — try again";
      return;
    }
    const char *target=u->has_session ? u->session_key : u->request_id;
    RFFloorAccess live=rf_floor_access(&app->store,target);
    p->can_cancel=live.cancel && !strcmp(live.request,u->request_id);
    p->can_wrap=live.wrap && !strcmp(live.request,u->request_id);
    strcpy(p->goal_action.read_key,u->read_key);
    if (!p->can_cancel && !p->can_wrap && !*p->goal_action.read_key) return;
    strcpy(p->goal_action.selection,target);
    strcpy(p->request_id,u->request_id);
    session_status(p->goal_action.status,u);
    p->more_open=1;
    p->notice=NULL;
    suspend_editor(app);
#ifdef RF_NOC_CLIENT
    if (p->can_cancel) rf_noc_worker_select(app->noc,RF_FLOOR,p->request_id);
#endif
    return;
  }
  if (p->cancel_armed) {
    if (id==ELEM_CANCEL_GOAL && p->can_cancel) tool_action(app,2);
  } else if (id==ELEM_TOOL0+2 && p->can_cancel) {
    strcpy(p->cancel_target,p->request_id);
    p->cancel_armed=1;
    p->more_open=0;
    return;
  } else if (id==ELEM_TOOL0 || id==ELEM_TOOL0+1) tool_action(app,id-ELEM_TOOL0);
  p->cancel_armed=p->more_open=p->can_wrap=p->can_cancel=0;
  p->cancel_target[0]=p->request_id[0]=p->goal_action.selection[0]=0;
  select_screen(app);
}

static int floor_action(App *app,int id)
{
  Pane *p=app->pane;
  if (p->module!=RF_FLOOR) return 0;
  if (p->confirm_read_all) {
    p->confirm_read_all=0;
#ifdef RF_NOC_CLIENT
    if (id==ELEM_F_CONFIRM && sessions_mode(app))
      p->notice=rf_noc_worker_action(app->noc,"read","/api/pi-sessions/read",NULL) ? "Marking all sessions read…" : "Busy — try again";
#endif
    app->dirty=1;
    return 1;
  }
  if (id==ELEM_F_READ && sessions_mode(app) && !p->search_on && !pane_layer(p)) {
    suspend_editor(app);
    p->confirm_read_all=app->dirty=1;
    return 1;
  }
  RFFloorPanel *panel=&p->panel;
  if (!panel->section && (id<ELEM_F_DETAILS || id>ELEM_F_RESPONSES)) return 0;
  app->dirty=1;
  if (id==ELEM_F_DONE) floor_close(app);
  else if (id==ELEM_F_DETAILS) floor_open(app,p->request_only ? FLOOR_LIVE : FLOOR_INFO,0);
  else if (id==ELEM_F_AGENT) {
    stop_agent_search(app);
    p->agents_open=0;
    rf_session_clear(&p->smodel);
    floor_open(app,FLOOR_RUN,0);
  } else if (id==ELEM_F_TOTALS) floor_open(app,p->stats_scope ? FLOOR_COMBINED : FLOOR_USAGE,0);
  else if (id==ELEM_F_RESPONSES) floor_open(app,FLOOR_RESPONSES,0);
  else if (id>ELEM_F_TAB && id<=ELEM_F_TAB+FLOOR_DELEGATES) floor_open(app,id-ELEM_F_TAB,0);
  else if (id==ELEM_F_ERRORS || id==ELEM_F_USAGE)
    floor_change(app,p->access.tip,p->access.hide_errors^(id==ELEM_F_ERRORS),p->access.usage^(id==ELEM_F_USAGE));
  else if (id>=ELEM_F_ROW && id<ELEM_F_ROW+panel->count) {
    RFFloorLine *r=&panel->rows[id-ELEM_F_ROW];
    if (r->action==FLOOR_PIN) floor_change(app,r->value,p->access.hide_errors,p->access.usage);
    else if (r->action==FLOOR_PAGE) floor_open(app,FLOOR_RESPONSES,r->value);
    else if (r->action==FLOOR_OPEN_AGENT) floor_link(app,r->key);
  }
  return 1;
}
#endif
