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
  panel->first=panel->confirm=panel->failed=panel->pending=0;
  panel->offset=offset;
  floor_reload(app);
#ifdef RF_NOC_CLIENT
  if (section==FLOOR_CONFIG || section==FLOOR_RESPONSES) {
    char value[32];
    snprintf(value,sizeof value,"%d",offset);
    int config=section==FLOOR_CONFIG;
    panel->pending=rf_noc_worker_action(app->noc,config ? "floor-config" : "responses",config ? "" : p->thread,value);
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
    select_agent(app,i,0);
    return;
  }
  rf_session_clear(&p->smodel);
  p->notice="Agent transcript not synced";
}
static int floor_action(App *app,int id)
{
  Pane *p=app->pane;
  if (p->module!=RF_FLOOR) return 0;
  RFFloorPanel *panel=&p->panel;
  if (!panel->section && (id<ELEM_F_CONFIG || id>ELEM_F_RESPONSES)) return 0;
  app->dirty=1;
  if (id==ELEM_F_DONE) floor_close(app);
  else if (id==ELEM_F_CONFIG || id==ELEM_F_REFRESH) floor_open(app,FLOOR_CONFIG,id==ELEM_F_REFRESH);
  else if (id==ELEM_F_READ || id==ELEM_F_KEEP) panel->confirm=id==ELEM_F_READ;
  else if (id==ELEM_F_CONFIRM && panel->confirm) {
#ifdef RF_NOC_CLIENT
    p->notice=rf_noc_worker_action(app->noc,"read","/api/pi-sessions/read",NULL) ? "Marking all sessions read…" : "Busy — try again";
#endif
    floor_close(app);
  } else if (id==ELEM_F_DETAILS) floor_open(app,p->request_only ? FLOOR_LIVE : FLOOR_INFO,0);
  else if (id==ELEM_F_AGENT) {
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
    else if (r->action==FLOOR_TASK) {
      /* Re-resolve by source and entry, not the row number at open. */
      for (int i=0;i<p->win_n;i++) {
        const RFEntry *e=p->win_entries+i;
        const char *slash=*e->origin ? strchr(e->id,'/') : NULL;
        char owner[128];
        snprintf(owner,sizeof owner,"%.64s:%.48s",slash ? e->origin : p->thread,slash ? slash+1 : e->id);
        if (strcmp(owner,p->card_owner) || strcmp(e->card,"spawn")) continue;
        floor_close(app);
        p->reading_task=1;
        activate_control(app,ELEM_ROWS+(int)(p->count-1-p->win_first-i));
        p->reading_task=0;
        return 1;
      }
      p->notice="Task no longer visible";
    }
  }
  return 1;
}
#endif
