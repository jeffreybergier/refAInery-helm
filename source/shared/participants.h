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
  free(request);
  if (rc!=SQLITE_OK) return;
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

static void filter_agents(Pane *p)
{
  p->agent_first=0;
  p->presentation.touch=(RFTouch){0};
  if (!p->agent_count) return;
  p->agent_count=1;
  for (size_t i=(size_t)p->agent_begin;i<p->smodel.children_count;i++) {
    const RFUnitChild *c=p->smodel.children+i;
    if (c->unit!=p->agent_root) continue;
    if (!rf_session_contains(c->participant,p->search) && !rf_session_contains(c->agent,p->search) &&
        !rf_session_contains(c->title,p->search)) continue;
    p->smodel.children[p->agent_begin+p->agent_count-1].roster_index=(int)i-p->agent_begin+1;
    ++p->agent_count;
  }
}

static void stop_agent_search(App *app)
{
  Pane *p=app->pane;
  if (p->agents_open && p->search_on) {
    if (app->text_pane==p) stop_text(app);
    p->search_on=0;
    p->search[0]=0;
    filter_agents(p);
  }
}

static void select_agent(App *app, int n, int lead_only)
{
  Pane *p = app->pane;
  stop_agent_search(app);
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
  int tier=p->tier;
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
    p->lead_only=lead_only;
    open_detail(app);
#ifdef RF_NOC_CLIENT
    if (app->noc && tier>=1 && tier<=4 && p->tier!=tier) {
      char value[]={(char)('0'+tier),0};
      if (rf_noc_worker_action(app->noc,"tier",p->thread,value)) p->tier_pending=tier;
    }
#else
    (void)tier;
#endif
  } else if (p->lead_only!=lead_only) {
    p->lead_only=lead_only;
    refresh_visible_detail(app);
  }
}

static int floor_badge_select(App *a,int row,int x,int y)
{
  Pane *p=a->pane;
  long k=p->count-row-1-p->win_first;
  int i=row-(int)p->lv.first;
  if (k<0 || k>=p->win_n || i<0 || i>=p->lv.measured) return 0;
  const RFEntry *e=p->win_entries+k;
  int top=list_top(a)+rf_list_y(&p->lv,row,CHAT_ESTIMATE)-(int)p->lv.pos;
  SDL_Rect bubble=chat_bubble(&p->lv,i,floor_mine(e),a->width,top);
  SDL_Rect badge=floor_badge(bubble,floor_mine(e));
  SDL_Point point={x,y};
  if (!SDL_PointInRect(&point,&badge) && (!p->lv.name[i] || y<bubble.y || y>bubble.y+23 || x<bubble.x || x>=bubble.x+bubble.w)) return 0;
  if (!*e->agent_ref || !strcmp(e->actor,"user")) return 0;
  p->tap.serial=0;
  load_agents(a);
  for (int n=0;n<p->agent_count;n++) {
    const char *id=n ? p->smodel.children[p->agent_begin+n-1].agent : p->smodel.units[p->agent_root].agent;
    if (!strcmp(id,e->agent_ref)) { select_agent(a,n,1); return 1; }
  }
  rf_session_clear(&p->smodel);
  return 0;
}

static void dashboard_action(App *app, int id)
{
  Pane *p = app->pane;
  app->dirty = 1;
  if (id==ELEM_STATCLOSE) {
    p->stats_open=p->stats_loading=0;
  } else if (id>=ELEM_STATS_TAB && id<ELEM_STATS_TAB+4) {
    p->stats_tab=id-ELEM_STATS_TAB;
    p->stats_scroll=0;
    p->presentation.touch=(RFTouch){0};
  } else if (id>=ELEM_STATS_SORT && id<ELEM_STATS_SORT+6) {
    if (p->stats_tab==3) p->agent_order=id-ELEM_STATS_SORT;
    else p->tool_order=id-ELEM_STATS_SORT;
    stats_sort(p);
    p->stats_scroll=0;
  } else if (id==ELEM_COVERAGE) p->stats_coverage=!p->stats_coverage;
  else if (id>=ELEM_BUCKET && id<ELEM_BUCKET+RF_BUCKETS)
    p->bucket = p->bucket == id-ELEM_BUCKET ? -1 : id-ELEM_BUCKET;
  else if (id>=ELEM_ROWS && p->stats_tab==0) p->span=p->span==id-ELEM_ROWS ? -1 : id-ELEM_ROWS;
  else if (id>=ELEM_ROWS && p->stats_tab==1) p->stats_model=p->stats_model==id-ELEM_ROWS ? -1 : id-ELEM_ROWS;
  else if (p->stats_tab==3 && id>=ELEM_ROWS && id<ELEM_ROWS+p->stats.agents) {
    const char *key = p->stats.agent[id-ELEM_ROWS].key;
    if (!*key) return;
    load_agents(app);
    for (int i=0;i<p->agent_count;++i) {
      const char *target = i ? p->smodel.children[p->agent_begin+i-1].key : p->smodel.units[p->agent_root].session_key;
      if (strcmp(key,target)) continue;
      p->stats_open=0;
      select_agent(app,i,1);
      return;
    }
    rf_session_clear(&p->smodel);
  }
}
#endif
