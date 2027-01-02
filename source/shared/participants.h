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

// @relation(RF-SW-HELM-036, scope=range_start, role=Implementation)
// @relation(RF-SW-HELM-039, scope=range_start, role=Implementation)
/* A separate pane owns the rollup, never a second draft or chat window. */
static int open_statistics(App *app,const RFRoute *route)
{
  Pane *lead=app->pane;
  if (depth_of(app,lead)!=CHAT_DEPTH || !lead->session_managed || !lead->access.root ||
      lead->request_only || lead->access.removed) return 0;
  int editing=app->text_pane==lead && !lead->composing;
  if (!go(app,CHAT_DEPTH+1)) return 0;
  Pane *p=app->pane;
  p->floor_destination=LINK_STATS;
  p->stats_editor=editing;
  p->stats_open=p->session_managed=1;
  p->access=lead->access;
  p->tier=lead->tier_pending ? lead->tier_pending : lead->tier;
  if (lead->tier_pending) p->access.hide_errors=!lead->pending_errors;
  p->newest=lead->newest;
  p->bucket=p->span=p->stats_model=-1;
  strcpy(p->thread,lead->thread);
  strcpy(p->group,lead->group);
  strcpy(p->stats_key,lead->thread);
  strcpy(p->title,"Statistics");
  if (route) {
    int tab=route->params[RF_PARAM_TAB],sort=route->params[RF_PARAM_SORT];
    p->stats_tab=*route->from_stats ? 3 : tab ? tab-1 : 0;
    if (p->stats_tab==3 && sort) p->agent_order=sort-1;
    if (p->stats_tab==2) p->tool_order=sort==5;
    strcpy(p->stats_anchor,route->from_stats);
  }
  load_agents(app);
  rf_session_clear(&p->smodel);
#ifdef RF_NOC_CLIENT
  if (app->noc) p->stats_loading=STATS_QUEUED; /* Issue when visible and the link worker is free. */
#endif
  select_screen(app);
  return 1;
}

/* Build the same verified path for a card, Stats selection or cold URL. Do
 * not use roster order or depth as a substitute for a parent identity. */
static int agent_path(App *app,const RFSessionModel *model,int root,const char *key,
                      const RFRoute *route,int landing)
{
  const RFUnit *lead=&model->units[root];
  RFUnitChild chain[LAST_DEPTH-CHAT_DEPTH];
  int count=0;
  char target[RF_ID_SIZE];
  snprintf(target,sizeof target,"%s",key);
  while (strcmp(target,lead->session_key)) {
    if (count>=LAST_DEPTH-CHAT_DEPTH) return 0;
    const RFUnitChild *child=NULL;
    for (size_t i=0;i<model->children_count;i++) {
      const RFUnitChild *entry=model->children+i;
      if (entry->unit==root && !strcmp(entry->key,target)) {
        if (child) return 0;
        child=entry;
      }
    }
    if (!child) return 0;
    RFFloorAccess access=rf_floor_access(&app->store,target);
    if (!*access.parent || strcmp(access.agent,child->agent)) return 0;
    chain[count++]=*child;
    strcpy(target,access.parent);
  }
  RFUnit unit=*lead;
  Pane *from=app->pane;
  RFFloorPreferences inherit={from->tier,from->newest,!from->access.hide_errors};
  /* Verify the entire recorded chain before dropping unvisited parents. */
  const char *entry=route ? route->from_stats : from->floor_destination==LINK_STATS ? key : from->from_stats;
  int ranked=*entry!=0;
  if (ranked) {
    while (count && strcmp(chain[count-1].key,entry)) --count;
    if (!count || !lead->managed || count+CHAT_DEPTH+1>LAST_DEPTH || strlen(entry)>64) return 0;
  }
  if (route) {
    RFDestination kind=*unit.request_id ? LINK_JOB : *unit.run_id ? LINK_RUN : LINK_SESSION;
    if (!open_unit_at(app,&unit,kind,CHAT_DEPTH,ranked ? route : NULL,NULL)) return 0;
    if (ranked && !open_statistics(app,route)) return 0;
  } else if (strcmp(app->panes[CHAT_DEPTH].thread,unit.session_key)) return 0;
  int depth=CHAT_DEPTH+ranked;
  if (ranked && app->panes[depth].floor_destination!=LINK_STATS) return 0;
  while (count) {
    const RFUnitChild *c=&chain[--count];
    ++depth;
    if (depth<=app->leaf && !strcmp(app->panes[depth].thread,c->key)) continue;
    strcpy(unit.session_key,c->key);
    strcpy(unit.agent,c->agent);
    strcpy(unit.participant,c->participant);
    strcpy(unit.title,c->title);
    unit.has_request=0;
    unit.has_session=1;
    app->pane=&app->panes[depth-1];
    if (!open_unit_at(app,&unit,LINK_SESSION,depth,count && !ranked ? NULL : route,route ? NULL : &inherit)) return 0;
    if (ranked) {
      strcpy(app->pane->from_stats,entry);
      app->pane->agent_order=app->panes[CHAT_DEPTH+1].agent_order;
    }
  }
  if (app->leaf>depth) {
    app->pane=&app->panes[app->leaf];
    if (!go(app,depth)) return 0;
    select_screen(app);
  }
  if (landing) {
    app->pane->delegation_landing=landing;
    land_delegation(app);
  }
  return 1;
}

// @relation(RF-SW-HELM-039, scope=range_end)
static void select_agent_at(App *app, int n, int lead_only, int landing)
{
  Pane *p = app->pane;
  if (n<0 || n>=p->agent_count) return;
  if (p->session_managed) {
    const char *key=n ? p->smodel.children[p->agent_begin+n-1].key : p->smodel.units[p->agent_root].session_key;
    p->agents_open=0;
    if (!agent_path(app,&p->smodel,p->agent_root,key,NULL,landing)) p->notice="Delegated transcript unavailable";
    rf_session_clear(&p->smodel);
    return;
  }
  RFUnit unit = p->smodel.units[p->agent_root];
  if (n) {
    const RFUnitChild *child = &p->smodel.children[p->agent_begin+n-1];
    snprintf(unit.session_key,sizeof unit.session_key,"%s",child->key);
    snprintf(unit.title,sizeof unit.title,"%s",child->title);
    snprintf(unit.participant,sizeof unit.participant,"%s",child->participant);
    snprintf(unit.agent,sizeof unit.agent,"%s",child->agent);
    unit.has_request = 0; /* Root-only actions do not follow the selection. */
  }
  int tier=p->tier,newest=p->newest;
  p->agents_open = 0;
  rf_session_clear(&p->smodel);
  if (strcmp(p->thread,unit.session_key)) {
    int next=landing ? depth_of(app,p)+1 : CHAT_DEPTH;
    if (next>LAST_DEPTH) { p->notice="Navigation limit reached"; return; }
    if (!go(app,next)) return;
    p = app->pane;
    p->screen=DETAIL;
    p->newest=newest;
    p->tier=tier;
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
    p->delegation_landing=landing;
    land_delegation(app);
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

static void select_agent(App *app,int n,int lead_only)
{
  select_agent_at(app,n,lead_only,0);
}

static void follow_delegation(App *app,const RFEntry *e)
{
  Pane *p=app->pane;
  if (*e->delegate_key && group_view(p)) {
    load_agents(app);
    for (int n=1;n<p->agent_count;n++) {
      const RFUnitChild *c=p->smodel.children+p->agent_begin+n-1;
      if (!strcmp(c->key,e->delegate_key) && !strcmp(c->agent,e->delegate) &&
          rf_store_same_version(p->chat_version,rf_store_floor_version(&app->store))) {
        select_agent_at(app,n,1,!strcmp(e->card,"spawn") ? 1 : 2);
        return;
      }
    }
    rf_session_clear(&p->smodel);
  }
  p->notice="Delegated transcript unavailable";
}
// @relation(RF-SW-HELM-036, scope=range_end)

static int floor_badge_select(App *a,int row,int x,int y)
{
  Pane *p=a->pane;
  long k=p->count-row-1-p->win_first;
  int i=row-(int)p->lv.first;
  if (k<0 || k>=p->win_n || i<0 || i>=p->lv.measured) return 0;
  const RFEntry *e=p->win_entries+k;
  if (agent_activity(e)) return 0;
  int top=list_top(a)+rf_list_y(&p->lv,row,CHAT_ESTIMATE)-(int)p->lv.pos;
  SDL_Rect bubble=chat_bubble(&p->lv,i,floor_mine(e),a->width,top);
  SDL_Rect badge=floor_badge(bubble,floor_mine(e));
  SDL_Point point={x,y};
  if (!SDL_PointInRect(&point,&badge) && (!p->lv.name[i] || y<bubble.y || y>bubble.y+23 || x<bubble.x || x>=bubble.x+bubble.w)) return 0;
  if (delegation_card(e)) { follow_delegation(a,e); return 1; }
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
  if (p->stats_menu) {
    p->stats_menu=0;
    if (id<ELEM_STATS_SORT || id>=ELEM_STATS_SORT+(p->stats_tab==3 ? 6 : 2)) return;
  } else if (p->session_managed && id>=ELEM_STATS_SORT && id<ELEM_STATS_SORT+6) return;
  if (id==ELEM_STATCLOSE) {
    p->stats_open=p->stats_loading=0;
  } else if (id>=ELEM_STATS_TAB && id<ELEM_STATS_TAB+4) {
    if (p->session_managed && p->stats_tab==id-ELEM_STATS_TAB) {
      p->stats_menu=p->stats_tab>=2;
      p->presentation.touch=(RFTouch){0};
      return;
    }
    p->stats_tab=id-ELEM_STATS_TAB;
    p->stats_anchor[0]=0;
    p->stats_scroll=0;
    p->presentation.touch=(RFTouch){0};
  } else if (id>=ELEM_STATS_SORT && id<ELEM_STATS_SORT+6) {
    if (p->stats_tab==3) p->agent_order=id-ELEM_STATS_SORT;
    else p->tool_order=id-ELEM_STATS_SORT;
    stats_sort(p);
    p->stats_anchor[0]=0;
    p->presentation.touch=(RFTouch){0};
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
      if (p->floor_destination==LINK_STATS) {
        if (!i) {
          rf_session_clear(&p->smodel);
          if (go(app,CHAT_DEPTH)) select_screen(app);
          return;
        }
        strcpy(p->stats_anchor,key);
        p->stats_offset=(id-ELEM_ROWS)*STATS_AGENT_HEIGHT-p->stats_scroll;
      } else p->stats_open=0;
      select_agent(app,i,1);
      return;
    }
    rf_session_clear(&p->smodel);
    p->notice="Agent transcript unavailable";
  }
}
#endif
