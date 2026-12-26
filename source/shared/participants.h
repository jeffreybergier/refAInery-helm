#ifndef RF_PARTICIPANTS_H
#define RF_PARTICIPANTS_H

/* A fresh, unfiltered projection keeps the roster independent of inbox search,
 * unread and scope. Never route a write using display names or chart labels. */
static void load_agents(App *app)
{
  Pane *p = app->pane;
  p->agent_first = p->agent_count = p->agent_begin = 0;
  RFSessionQuery q = {.scope=RF_SCOPE_ALL};
  RFSession *members = NULL;
  size_t count = 0;
  RFRequest *request = calloc(1,sizeof *request);
  if (!request) return;
  int rc = rf_store_roster(&app->store,p->thread,&members,&count);
  int has_request = p->session_managed && rf_store_request_state(&app->store,p->group,p->thread,request)==SQLITE_OK && *request->status;
  if (has_request && count) {
    snprintf(request->id,sizeof request->id,"%s",p->group);
    snprintf(request->run,sizeof request->run,"%s",members[0].m_run);
  }
  if (rc==SQLITE_OK) rc = rf_session_build(members,count,request,has_request,&q,&p->smodel);
  free(members);
  if (rc!=SQLITE_OK) { free(request); return; }
  p->smodel.owned_requests = request;
  for (size_t i=0;i<p->smodel.count;++i) {
    const RFUnit *root = &p->smodel.units[i];
    if (!root->has_session || strcmp(root->key,p->group)) continue;
    p->agent_root = (int)i;
    p->agent_count = 1;
    for (size_t j=0;j<p->smodel.children_count;++j) {
      if (p->smodel.children[j].unit != (int)i) continue;
      if (p->agent_count == 1) p->agent_begin = (int)j;
      ++p->agent_count;
    }
    return;
  }
}

static void select_agent(App *app, int n, int show_stats)
{
  Pane *p = app->pane;
  if (n<0 || n>=p->agent_count) return;
  RFUnit unit = p->smodel.units[p->agent_root];
  if (n) {
    const RFUnitChild *child = &p->smodel.children[p->agent_begin+n-1];
    snprintf(unit.session_key,sizeof unit.session_key,"%s",child->key);
    snprintf(unit.title,sizeof unit.title,"%s",child->title);
    snprintf(unit.participant,sizeof unit.participant,"%s",child->participant);
    snprintf(unit.agent,sizeof unit.agent,"%s",child->agent);
    unit.has_request = 0; /* Root-only actions do not follow the selection. */
  }
  p->agents_open = 0;
  rf_session_clear(&p->smodel);
  if (strcmp(p->thread,unit.session_key)) {
    if (!go(app,DETAIL)) return;
    p = app->pane;
    snprintf(p->thread,sizeof p->thread,"%s",unit.session_key);
    snprintf(p->title,sizeof p->title,"%s",unit.title);
    snprintf(p->participant,sizeof p->participant,"%s",unit.participant);
    snprintf(p->agent_id,sizeof p->agent_id,"%s",unit.agent);
    snprintf(p->group,sizeof p->group,"%s",unit.key);
    if (unit.has_request) snprintf(p->request_id,sizeof p->request_id,"%s",unit.key);
    p->session_detail = 1;
    p->session_managed = unit.managed;
    open_detail(app);
  }
  if (show_stats) activate_control(app,ELEM_TOOL0+3);
}

static void dashboard_action(App *app, int id)
{
  Pane *p = app->pane;
  app->dirty = 1;
  int page = (int)fmax(60,app->height-stats_top(p)-52);
  if (id == ELEM_STATCLOSE) p->stats_open = 0;
  else if (id == ELEM_NEXT || id == ELEM_PREV) stats_move(app,id == ELEM_NEXT ? page : -page);
  else if (id == ELEM_SINGLE || id == ELEM_COMBINED) {
    p->stats_scope = id == ELEM_COMBINED && p->stats.combined;
    p->bucket = p->span = -1;
    p->stats_scroll = 0;
  } else if (id>=ELEM_BUCKET && id<ELEM_BUCKET+RF_BUCKETS)
    p->bucket = p->bucket == id-ELEM_BUCKET ? -1 : id-ELEM_BUCKET;
  else if (id>=ELEM_SPAN && id<ELEM_SPAN+RF_SPANS)
    p->span = p->span == id-ELEM_SPAN ? -1 : id-ELEM_SPAN;
  else if (id>=ELEM_MEMBER && id<ELEM_MEMBER+p->stats.agents) {
    const char *key = p->stats.agent[id-ELEM_MEMBER].key;
    load_agents(app);
    for (int i=0;i<p->agent_count;++i) {
      const char *target = i ? p->smodel.children[p->agent_begin+i-1].key : p->smodel.units[p->agent_root].session_key;
      if (strcmp(key,target)) continue;
      if (!strcmp(key,p->thread)) { p->stats_scope = p->stats_scroll = 0; rf_session_clear(&p->smodel); }
      else { p->stats_open = 0; select_agent(app,i,1); }
      return;
    }
    rf_session_clear(&p->smodel);
  }
}
#endif
