#ifndef RF_DASHBOARD_H
#define RF_DASHBOARD_H
// @relation(RF-SW-HELM-024, scope=range_start, role=Implementation)
static const char *const rank_names[]={"Cost","Tokens","Duration","Tool Calls","Errors","Timeline"};
static const char *const token_names[]={"Uncached Input","Output Incl. Reasoning","Cache Reads","Cache Writes","Reasoning Within Output","Total Tokens"};
static int stats_top(const Pane *p)
{ return NAV_BAR_H+46+(p->stats_tab==3 ? 84 : p->stats_tab==2 ? 70 : 0); }
static int stats_bottom(const App *app) { return app->height-(app->pane->stats_tab==1 ? 48 : 4); }
static int stats_height(const Pane *p)
{
  const RFSummary *s=&p->stats.scope[p->stats_scope];
  switch (p->stats_tab) {
    case 3: return p->stats.agents*102+48;
    case 2: return (s->tools+1)*40+12;
    case 1: return 415+s->models*64+(p->stats_model>=0 ? 156 : 0);
    default: return 532+(p->stats_coverage ? 118 : 0)+s->spans*26+s->models*64;
  }
}
static int stats_max(const App *app)
{
  const Pane *p=app->pane;
  return p->stats_ready ? SDL_max(0,stats_top(p)+stats_height(p)-stats_bottom(app)) : 0;
}
static int stats_rank(const void *a,const void *b)
{
  const RFAgentCount *x=a,*y=b;
  return x->rank==y->rank ? x->badge-y->badge : x->rank<y->rank ? 1 : -1;
}
static int stats_calls(const void *a,const void *b)
{
  const RFToolCount *x=a,*y=b;
  return x->calls==y->calls ? strcmp(x->name,y->name) : x->calls<y->calls ? 1 : -1;
}
static int stats_errors(const void *a,const void *b)
{
  const RFToolCount *x=a,*y=b;
  return x->errors==y->errors ? stats_calls(a,b) : x->errors<y->errors ? 1 : -1;
}
/* Run only on publication or an explicit sort, not during layout. */
static void stats_sort(Pane *p)
{
  RFStatistics *d=&p->stats;
  RFSummary *s=&d->scope[p->stats_scope];
  if (s->tools>1) qsort(s->tool,(size_t)s->tools,sizeof *s->tool,p->tool_order ? stats_errors : stats_calls);
  for (int i=0;i<d->agents;i++) {
    RFAgentCount *r=d->agent+i;
    double values[]={r->cost,r->tokens,(double)r->duration,(double)r->calls,(double)r->errors,r->start>0 ? -(double)r->start : -1e18};
    r->rank=values[p->agent_order];
  }
  if (d->agents>1) qsort(d->agent,(size_t)d->agents,sizeof *d->agent,stats_rank);
}
static void duration_text(char *out,size_t cap,int64_t ms)
{
  long long sec=ms/1000;
  if (ms<0) snprintf(out,cap,"—");
  else if (sec>=3600) snprintf(out,cap,"%lldh %lldm",sec/3600,sec/60%60);
  else if (sec>=60) snprintf(out,cap,"%lldm %llds",sec/60,sec%60);
  else if (ms && !sec) snprintf(out,cap,"%lld ms",(long long)ms);
  else snprintf(out,cap,"%llds",sec);
}
static void chart_time(char *out,size_t cap,int64_t ms)
{
  if (ms<=0) { snprintf(out,cap,"—"); return; }
  struct tm t=chat_time(ms);
  strftime(out,cap,"%H:%M:%S",&t);
}
static void stat_number(char out[48],double n,int cost)
{
  if (n<0) strcpy(out,"—");
  else snprintf(out,48,cost ? "$%.4f" : "%.0f",n);
}
static void stats_hit(App *app,RFControls *pass,int id,SDL_Rect box)
{
  int top=stats_top(app->pane);
  if (box.y<top) { box.h-=top-box.y; box.y=top; }
  box.h=SDL_min(box.h,stats_bottom(app)-box.y);
  if (box.h>0) rf_control(pass,(RFControl){.id=id,.frame=box,.style=RF_CUSTOM});
}
static void stat_label(App *a,const char *text,int x,int y,int w,RFTextStyle style)
{
  if (y+26>stats_top(a->pane) && y<stats_bottom(a)) rf_label(&a->ui,text,x,y,w,1,style);
}
static void stat_pair(App *a,int y,const char *name,const char *value)
{
  int x=a->width*3/5;
  stat_label(a,name,16,y,x-20,RF_DETAIL);
  stat_label(a,value,x,y,a->width-x-10,RF_SIGNAL);
}
static void activity_plot(App *a,RFControls *pass,const RFSummary *s,int y)
{
  if (y+198<stats_top(a->pane) || y>=stats_bottom(a)) return;
  Pane *p=a->pane;
  int w=a->width-36,peak=1;
  if (pass->paint) {
    stat_label(a,"Activity",16,y,95,RF_DETAIL_TITLE);
    stat_label(a,"Replies",a->width-168,y,76,RF_SIGNAL);
    stat_label(a,"Tool Calls",a->width-92,y,84,RF_ACCENT);
    rf_round_fill(&a->ui,(SDL_Rect){12,y+28,w+12,104},a->theme->plate,8,0);
    if (!s->buckets) stat_label(a,"No recorded intervals",28,y+66,w-20,RF_CAPTION);
  }
  for (int i=0;i<s->buckets;i++) peak=SDL_max(peak,SDL_max(s->activity[i].responses,s->activity[i].calls));
  for (int i=0;i<s->buckets;i++) {
    const RFBucket *b=s->activity+i;
    int x=18+i*w/s->buckets,step=18+(i+1)*w/s->buckets-x;
    stats_hit(a,pass,ELEM_BUCKET+i,(SDL_Rect){x,y+28,step,104});
    if (!pass->paint) continue;
    if (i==p->bucket) rf_fill(a->renderer,(SDL_Rect){x,y+30,step,100},a->theme->edge);
    int bar=SDL_max(1,(step-3)/2),h=(int)ceil(77.0*b->responses/peak),k=(int)ceil(77.0*b->calls/peak);
    if (h) rf_fill(a->renderer,(SDL_Rect){x+1,y+114-h,bar,h},a->theme->signal);
    if (k) rf_fill(a->renderer,(SDL_Rect){x+bar+2,y+114-k,bar,k},a->theme->brass);
    if (b->errors) rf_fill(a->renderer,(SDL_Rect){x+2,y+117,step-4,SDL_min(b->errors,11)},(SDL_Color){220,85,78,255});
  }
  if (!pass->paint) return;
  char buf[160],start[24],end[24];
  if (p->bucket>=0 && p->bucket<s->buckets) {
    const RFBucket *b=s->activity+p->bucket;
    int64_t t=s->first+p->bucket*SDL_max(0,s->width);
    chart_time(start,sizeof start,t); chart_time(end,sizeof end,SDL_min(s->first+s->duration,t+s->width));
    snprintf(buf,sizeof buf,"%s – %s   ·   %d replies",start,end,b->responses);
    stat_label(a,buf,18,y+137,w,RF_SIGNAL);
    snprintf(buf,sizeof buf,"%d calls · %d errors · %d compactions",b->calls,b->errors,b->compactions);
    stat_label(a,buf,18,y+157,w,RF_CAPTION);
    snprintf(buf,sizeof buf,"%d assigned · %d returned",b->spawns,b->returns);
    stat_label(a,buf,18,y+176,w,RF_CAPTION);
  } else {
    if (!s->buckets) return;
    chart_time(start,sizeof start,s->first); chart_time(end,sizeof end,s->first>0 && s->duration>=0 ? s->first+s->duration : 0);
    snprintf(buf,sizeof buf,"%s – %s",start,end);
    stat_label(a,buf,18,y+138,w,RF_CAPTION);
    stat_label(a,"Tap a bar to inspect · Red marks errors",18,y+159,w,RF_FOOTNOTE);
  }
}
static void stats_models(App *a,RFControls *pass,const RFSummary *s,int y,int detail)
{
  int w=a->width;
  if (pass->paint) stat_label(a,detail ? "Models" : "Cost by Model",16,y,w-32,RF_DETAIL_TITLE);
  y+=28;
  int skip=SDL_max(0,(stats_top(a->pane)-y-156)/64);
  y+=skip*64;
  if (detail && a->pane->stats_model>=0 && a->pane->stats_model<skip) y+=156;
  for (int i=skip;i<s->models && y<stats_bottom(a);i++,y+=64) {
    const RFModelCount *m=s->model+i;
    char buf[190],value[48];
    if (detail) stats_hit(a,pass,ELEM_ROWS+i,(SDL_Rect){10,y,w-20,62});
    if (pass->paint) {
      stat_number(value,m->cost,1);
      stat_pair(a,y,*m->name ? m->name : "Unattributed",value);
      stat_number(value,m->tokens[5],0);
      snprintf(buf,sizeof buf,"%s  ·  %s tokens",*m->provider ? m->provider : "Unknown Provider",value);
      stat_label(a,buf,16,y+22,w-32,RF_CAPTION);
      if (m->cost>0 && s->cost>0) rf_fill(a->renderer,(SDL_Rect){16,y+46,(int)((w-32)*fmin(1,m->cost/s->cost)),3},a->theme->signal);
    }
    if (detail && a->pane->stats_model==i) {
      if (pass->paint) for (int j=0;j<6;j++) {
        stat_number(value,m->tokens[j],0); stat_pair(a,y+60+j*26,token_names[j],value);
      }
      y+=156;
    }
  }
}
static void stats_overview(App *a,RFControls *pass,const RFSummary *s,int y)
{
  Pane *p=a->pane;
  int w=a->width;
  char buf[220],v[48],b[48];
  if (pass->paint) {
    rf_round_fill(&a->ui,(SDL_Rect){10,y,w-20,86},a->theme->plate,10,0);
    stat_label(a,!s->provider_costs ? "Estimated Cost" : s->provider_costs==s->cost_records ? "Reported Cost" : "Mixed Cost",20,y+8,w/2-22,RF_CAPTION);
    stat_label(a,"OpenRouter Baseline",w/2,y+8,w/2-12,RF_CAPTION);
    stat_number(v,s->cost,1); stat_number(b,s->baseline,1);
    stat_label(a,s->cost<0 ? "Cost: Not Recorded" : v,20,y+30,w/2-22,s->cost<0 ? RF_CAPTION : RF_HEADLINE);
    stat_label(a,b,w/2,y+30,w/2-15,RF_HEADLINE);
    snprintf(buf,sizeof buf,"Records: %d%s",s->records,s->cost_partial && s->cost_records ? " · partial" : "");
    stat_label(a,buf,20,y+60,w/2-20,RF_CAPTION);
    if (s->prices>=0 && s->priced>=0) snprintf(buf,sizeof buf,"%lld / %lld priced",(long long)s->priced,(long long)s->prices);
    else strcpy(buf,"Unavailable");
    stat_label(a,buf,w/2,y+60,w/2-16,RF_CAPTION);
    const char *coverage=s->baseline<0 ? "Baseline Unavailable" : s->priced<0 || s->priced!=s->prices || p->stats.missing || s->unreadable ? "Partial Coverage" : "Complete Coverage";
    snprintf(buf,sizeof buf,"%s %s%s",p->stats_coverage ? "−" : "+",coverage,s->stale ? " · Older Rates" : "");
    stat_label(a,buf,16,y+98,w-30,RF_ACCENT);
  }
  stats_hit(a,pass,ELEM_COVERAGE,(SDL_Rect){10,y+88,w-20,40});
  y+=132;
  if (p->stats_coverage) {
    if (pass->paint) {
      stat_label(a,"Saved usage estimates are not invoices.",16,y,w-32,RF_CAPTION);
      stat_label(a,"Partial prices do not measure savings.",16,y+20,w-32,RF_CAPTION);
      snprintf(buf,sizeof buf,"Catalog: %s",*s->fetched ? s->fetched : "Unavailable");
      stat_label(a,buf,16,y+40,w-32,RF_FOOTNOTE);
      snprintf(buf,sizeof buf,"%d missing transcripts · %d unreadable",p->stats.missing,s->unreadable);
      stat_label(a,buf,16,y+60,w-32,RF_CAPTION);
      if (s->priced>=0 && s->prices>=s->priced) {
        snprintf(buf,sizeof buf,"%lld unpriced records",(long long)(s->prices-s->priced));
        stat_label(a,buf,16,y+80,w-32,RF_CAPTION);
      }
      if (*s->proxies) { snprintf(buf,sizeof buf,"Proxies: %s",s->proxies); stat_label(a,buf,16,y+98,w-32,RF_FOOTNOTE); }
    }
    y+=118;
  }
  if (pass->paint) {
    duration_text(v,sizeof v,s->duration); stat_pair(a,y,"Recorded Span",v);
    stat_number(v,s->tokens[5],0); stat_pair(a,y+24,"Total Tokens",v);
    strcpy(v,"—"); if (s->input>0 && s->read>=0) snprintf(v,sizeof v,"%.1f%%",100*s->read/s->input);
    stat_pair(a,y+48,"Input Cached",v);
    snprintf(buf,sizeof buf,"%d replies · %d compactions",s->responses,s->compactions);
    stat_label(a,buf,16,y+72,w-32,RF_CAPTION);
  }
  y+=104;
  activity_plot(a,pass,s,y); y+=202;
  if (pass->paint) {
    snprintf(buf,sizeof buf,"Delegations · %d Returned · Peak %d",s->returned,s->peak);
    stat_label(a,buf,16,y,w-30,RF_DETAIL_TITLE);
  }
  y+=28;
  int first=SDL_max(0,(stats_top(p)-y)/26);
  for (int i=first;i<s->spans && y+26*i<stats_bottom(a);i++) {
    const RFSpan *d=s->delegation+i;
    int pos=y+26*i,l=w*2/5,len=w-l-16;
    stats_hit(a,pass,ELEM_ROWS+i,(SDL_Rect){12,pos,w-24,26});
    if (!pass->paint) continue;
    char assignment[RF_TITLE_SIZE];
    floor_task_title(assignment,d->title);
    if (p->span==i) {
      chart_time(v,sizeof v,d->start); chart_time(b,sizeof b,d->end);
      snprintf(buf,sizeof buf,"%s → %s · %s",v,d->end ? b : "Outstanding",assignment);
      stat_label(a,buf,16,pos,w-32,RF_SIGNAL); continue;
    }
    stat_label(a,assignment,16,pos,l-24,RF_CAPTION);
    if (s->duration<=0 || !d->start) continue;
    int x=(int)(len*fmax(0,fmin(1,((double)d->start-s->first)/s->duration)));
    int end=d->end ? (int)(len*fmax(0,fmin(1,((double)d->end-s->first)/s->duration))) : len;
    rf_fill(a->renderer,(SDL_Rect){l,pos+8,len,3},a->theme->edge);
    if (p->bucket>=0 && s->buckets) rf_fill(a->renderer,(SDL_Rect){l+len*p->bucket/s->buckets,pos,len/s->buckets,20},a->theme->plate);
    rf_fill(a->renderer,(SDL_Rect){l+x,pos+7,SDL_max(2,end-x),6},d->end ? a->theme->signal : a->theme->brass);
  }
  stats_models(a,pass,s,y+26*s->spans+12,0);
}
static void stats_usage(App *a,RFControls *pass,const RFSummary *s,int y)
{
  if (pass->paint) {
    char v[48];
    stat_label(a,"Token Mix",16,y,a->width-32,RF_DETAIL_TITLE);
    int x=16;
    SDL_Color colors[]={a->theme->brass,a->theme->dim,a->theme->signal,a->theme->edge};
    for (int i=0;i<6;i++) {
      stat_number(v,s->tokens[i],0);
      if (s->partial[i] && s->tokens[i]>=0) strcat(v," *");
      stat_pair(a,y+62+27*i,token_names[i],v);
      if (i<4 && s->tokens[5]>0 && s->tokens[i]>0) {
        int size=(int)((a->width-32)*fmin(1,s->tokens[i]/s->tokens[5]));
        rf_fill(a->renderer,(SDL_Rect){x,y+32,size,12},colors[i]); x+=size;
      }
    }
    stat_label(a,"* Partial recording · Reasoning is included in output",16,y+225,a->width-32,RF_FOOTNOTE);
    stat_number(v,s->assistant,0); stat_pair(a,y+254,"Assistant Tokens",v);
    stat_number(v,s->other,0); stat_pair(a,y+281,"Other Tokens",v);
    stat_label(a,"Excluding Cache Reads",16,y+308,a->width-32,RF_CAPTION);
    double sum=s->tokens[0]+s->tokens[1]+s->tokens[3];
    if (sum>0 && s->tokens[0]>=0 && s->tokens[1]>=0 && s->tokens[3]>=0) {
      x=16;
      for (int i=0;i<4;i++) if (i!=2) {
        int size=(int)((a->width-32)*s->tokens[i]/sum);
        rf_fill(a->renderer,(SDL_Rect){x,y+333,size,10},colors[i]); x+=size;
      }
    } else stat_label(a,"—",16,y+328,a->width-32,RF_CAPTION);
  }
  stats_models(a,pass,s,y+364,1);
}
static void stats_tools(App *a,const RFSummary *s,int y)
{
  int w=a->width;
  for (int i=SDL_max(0,(stats_top(a->pane)-y)/40);i<=s->tools && y+i*40<stats_bottom(a);i++) {
    const RFToolCount *t=i ? s->tool+i-1 : NULL;
    char value[48]; int pos=y+i*40;
    stat_label(a,!t ? "Total" : *t->name ? t->name : "Unknown",14,pos,w-168,i ? RF_DETAIL : RF_DETAIL_TITLE);
    stat_number(value,(double)(t ? t->calls : s->calls),0); stat_label(a,value,w-148,pos,70,RF_DETAIL);
    int64_t errors=t ? t->errors : s->errors;
    stat_number(value,(double)errors,0); stat_label(a,value,w-74,pos,68,errors>0 ? RF_CAPTION_ALERT : RF_DETAIL);
    rf_fill(a->renderer,(SDL_Rect){14,pos+30,w-28,1},a->theme->edge);
  }
}
static void stats_agents(App *a,RFControls *pass,const RFSummary *s,int y)
{
  Pane *p=a->pane;
  int w=a->width;
  if (pass->paint) {
    char title[96];
    snprintf(title,sizeof title,"%d Agents  ·  %s",p->stats.agents,p->agent_order==5 ? "Start to Finish" : "Highest First");
    stat_label(a,title,16,y,w-32,RF_CAPTION);
  }
  y+=30;
  for (int i=SDL_max(0,(stats_top(p)-y)/102);i<p->stats.agents && y+i*102<stats_bottom(a);i++) {
    RFAgentCount *r=p->stats.agent+i;
    int pos=y+102*i;
    SDL_Rect box={10,pos,w-20,96};
    if (*r->key) stats_hit(a,pass,ELEM_ROWS+i,box);
    if (!pass->paint) continue;
    rf_round_fill(&a->ui,box,a->theme->plate,8,0);
    char buf[240],v[48],cost[48],tokens[48],duration[48];
    char kind[RF_TITLE_SIZE];
    floor_task_title(kind,r->kind);
    snprintf(buf,sizeof buf,"%03d  %s%s",r->badge,*kind ? kind : r->id,r->badge==1 ? " · Lead" : "");
    stat_label(a,buf,18,pos+7,w-146,RF_SIGNAL);
    if (p->agent_order==5) chart_time(v,sizeof v,r->start);
    else if (p->agent_order==2) duration_text(v,sizeof v,r->duration);
    else stat_number(v,r->rank,p->agent_order==0);
    stat_label(a,*r->key ? v : "Unavailable",w-126,pos+7,112,RF_ACCENT);
    char assignment[RF_TITLE_SIZE];
    floor_task_title(assignment,r->title);
    stat_label(a,assignment,18,pos+31,w-36,RF_DETAIL);
    stat_number(cost,r->cost,1); stat_number(tokens,r->tokens,0); duration_text(duration,sizeof duration,r->duration);
    stat_number(v,(double)r->errors,0);
    snprintf(buf,sizeof buf,"%s · %s tokens · %s · %s errors",cost,tokens,duration,v);
    stat_label(a,buf,18,pos+55,w-36,RF_FOOTNOTE);
    double f=0,n=0;
    if (p->agent_order==5 && s->duration>0 && r->start && r->duration>=0) {
      f=fmax(0,fmin(1,(double)(r->start-s->first)/s->duration)); n=(double)r->duration/s->duration;
    } else if (p->agent_order!=5 && p->stats.agent[0].rank>0) n=r->rank/p->stats.agent[0].rank;
    if (n>0) rf_fill(a->renderer,(SDL_Rect){18+(int)(f*(w-36)),pos+81,SDL_max(2,(int)(fmin(n,1-f)*(w-36))),4},a->theme->signal);
  }
}
static void dashboard(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  int w=a->width,top=stats_top(p);
  SDL_Rect frame={0,0,w,a->height};
  if (pass->paint) rf_fill(a->renderer,frame,a->theme->soot);
  modal_header(a,pass,frame,*p->title ? p->title : "Untitled Session",ELEM_STATCLOSE,0,0,"Statistics");
  if (!p->stats_ready) {
    if (pass->paint) rf_label(&a->ui,p->stats_loading ? "Loading statistics…" : "Statistics unavailable. Close and retry.",20,85,w-40,2,RF_DETAIL);
    return;
  }
  const char *tabs[]={"Overview","Usage","Tools","Agents"};
  for (int i=0;i<4;i++) floor_tab(pass,ELEM_STATS_TAB+i,i*w/4,NAV_BAR_H+2,w/4,tabs[i],i==p->stats_tab,0);
  if (p->stats_tab==3) for (int i=0;i<6;i++)
    floor_tab(pass,ELEM_STATS_SORT+i,i%3*w/3,NAV_BAR_H+45+i/3*41,w/3,rank_names[i],p->agent_order==i,0);
  if (p->stats_tab==2) {
    for (int i=0;i<2;i++) floor_tab(pass,ELEM_STATS_SORT+i,i*w/2,NAV_BAR_H+46,w/2,i ? "Most Errors" : "Most Calls",p->tool_order==i,0);
    if (pass->paint) {
      rf_label(&a->ui,"Tool",14,top-26,w-168,1,RF_ACCENT);
      rf_label(&a->ui,"Calls",w-148,top-26,70,1,RF_ACCENT);
      rf_label(&a->ui,"Errors",w-74,top-26,70,1,RF_ACCENT);
    }
  }
  if (p->stats_tab==1) {
    floor_tab(pass,ELEM_F_TOTALS,6,stats_bottom(a)+4,w/2-6,"Usage Details",0,0);
    floor_tab(pass,ELEM_F_RESPONSES,w/2,stats_bottom(a)+4,w/2-6,"Responses",0,0);
  }
  SDL_Rect clip={0,top,w,stats_bottom(a)-top};
  if (!body_begin(a,pass,clip)) return;
  int y=top+6-SDL_min(stats_max(a),p->stats_scroll)-p->presentation.touch.shift;
  const RFSummary *s=p->stats.scope+p->stats_scope;
  if (p->stats_tab==0) stats_overview(a,pass,s,y);
  else if (p->stats_tab==1) stats_usage(a,pass,s,y);
  else if (p->stats_tab==2) { if (pass->paint) stats_tools(a,s,y); }
  else stats_agents(a,pass,s,y);
  body_end(a,pass);
}
// @relation(RF-SW-HELM-024, scope=range_end)
#endif
