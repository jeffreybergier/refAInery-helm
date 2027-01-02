#ifndef RF_DASHBOARD_H
#define RF_DASHBOARD_H
#include "ui_numbers.h"
#include "ui_tab_bar.h"
// @relation(RF-SW-HELM-024, scope=range_start, role=Implementation)
static const char *const rank_names[]={"Cost","Tokens","Duration","Tool Calls","Errors","Timeline"};
static const char *const token_names[]={"Uncached Input","Output Incl. Reasoning","Cache Reads","Cache Writes","Reasoning Within Output","Total Tokens"};
enum { STATS_AGENT_HEIGHT=124 };
static int stats_top(const Pane *p)
{
  if (p->session_managed) return NAV_BAR_H+46+(p->stats_tab==2 ? 30 : 0);
  return NAV_BAR_H+46+(p->stats_tab==3 ? 84 : p->stats_tab==2 ? 70 : 0);
}
static int stats_bottom(const App *app) { return app->height-(!app->pane->session_managed && app->pane->stats_tab==1 ? 48 : 4); }
static int stats_height(const Pane *p)
{
  const RFSummary *s=&p->stats.scope[p->stats_scope];
  switch (p->stats_tab) {
    case 3: return p->stats.agents*STATS_AGENT_HEIGHT+48;
    case 2: return (s->tools+1)*40+12;
    case 1: return 415+(p->session_managed ? 140 : 0)+s->models*64+(p->stats_model>=0 ? 156 : 0);
    default: return 532+(p->stats_coverage ? 118 : 0)+s->spans*26+s->models*64;
  }
}
static int stats_max(const App *app)
{
  const Pane *p=app->pane;
  return p->stats_ready ? SDL_max(0,stats_top(p)+stats_height(p)-stats_bottom(app)) : 0;
}
static inline void stats_restore_anchor(Pane *p,int height)
{
  if (!p->stats_ready || p->stats_tab!=3 || !*p->stats_anchor) return;
  for (int i=0;i<p->stats.agents;i++) if (!strcmp(p->stats.agent[i].key,p->stats_anchor)) {
    int limit=SDL_max(0,stats_top(p)+stats_height(p)-height+4);
    p->stats_scroll=SDL_clamp(i*STATS_AGENT_HEIGHT-p->stats_offset,0,limit);
    return;
  }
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
  return x->errors==y->errors ? strcmp(x->name,y->name) : x->errors<y->errors ? 1 : -1;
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
/* FLOOR omits rollup on a solo run. Never promote a single transcript
 * to goal totals when the roster or recorded spans indicate delegation. */
static inline int stats_single_lead(Pane *p)
{
  const RFSummary *s=p->stats.scope;
  if (!p->access.root || p->agent_count!=1 || s->spans || s->peak>0 || s->returned>0) return 0;
  RFAgentCount *r=calloc(1,sizeof *r);
  if (!r) return 0;
  *r=(RFAgentCount){.badge=1,.cost=s->cost,.tokens=s->tokens[5],.duration=s->duration,
    .start=s->first,.calls=s->calls,.errors=s->errors};
  if (strlen(p->thread)<sizeof r->key) strcpy(r->key,p->thread);
  snprintf(r->title,sizeof r->title,"%s",p->title);
  p->stats.agent=r;
  p->stats.agents=1;
  return 1;
}
static void chart_time(char *out,size_t cap,int64_t ms)
{
  if (ms<=0) { snprintf(out,cap,"—"); return; }
  struct tm t=chat_time(ms);
  strftime(out,cap,"%H:%M:%S",&t);
}
static void stat_right(App *a,const char *value,int x,int y,int w,SDL_Color ink)
{
  int size=SDL_max(10,SDL_min(15,(int)(1.55*w/SDL_max(1,strlen(value)))));
  rf_right_label(&a->ui,(SDL_Rect){x,y,w,22},value,size,ink);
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
  int x=SDL_min(a->width*3/5,SDL_max(a->width/2,a->width-20-(int)strlen(value)*10));
  stat_label(a,name,16,y,x-20,RF_DETAIL);
  stat_right(a,value,x,y,a->width-x-16,a->theme->signal);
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
    snprintf(buf,sizeof buf,"%s – %s   ·   %s replies",start,end,rf_count(b->responses).text);
    stat_label(a,buf,18,y+137,w,RF_SIGNAL);
    snprintf(buf,sizeof buf,"%s calls · %s errors · %s compactions",rf_count(b->calls).text,rf_count(b->errors).text,rf_count(b->compactions).text);
    stat_label(a,buf,18,y+157,w,RF_CAPTION);
    snprintf(buf,sizeof buf,"%s assigned · %s returned",rf_count(b->spawns).text,rf_count(b->returns).text);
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
    stat_label(a,s->cost<0 ? "Cost: Not Recorded" : v,20,y+30,w/2-22,
               s->cost<0 || strlen(v)*13u>(unsigned)(w/2-22) ? RF_CAPTION : RF_HEADLINE);
    stat_label(a,b,w/2,y+30,w/2-15,strlen(b)*13u>(unsigned)(w/2-15) ? RF_CAPTION : RF_HEADLINE);
    snprintf(buf,sizeof buf,"Records: %s%s",rf_count(s->records).text,s->cost_partial && s->cost_records ? " · partial" : "");
    stat_label(a,buf,20,y+60,w/2-20,RF_CAPTION);
    if (s->prices>=0 && s->priced>=0) snprintf(buf,sizeof buf,"%s / %s priced",rf_count(s->priced).text,rf_count(s->prices).text);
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
      snprintf(buf,sizeof buf,"%s missing transcripts · %s unreadable",rf_count(p->stats.missing).text,rf_count(s->unreadable).text);
      stat_label(a,buf,16,y+60,w-32,RF_CAPTION);
      if (s->priced>=0 && s->prices>=s->priced) {
        snprintf(buf,sizeof buf,"%s unpriced records",rf_count(s->prices-s->priced).text);
        stat_label(a,buf,16,y+80,w-32,RF_CAPTION);
      }
      if (*s->proxies) { snprintf(buf,sizeof buf,"Proxies: %s",s->proxies); stat_label(a,buf,16,y+98,w-32,RF_FOOTNOTE); }
    }
    y+=118;
  }
  if (pass->paint) {
    duration_text(v,sizeof v,s->duration); stat_pair(a,y,"Recorded Span",v);
    stat_number(v,s->tokens[5],0); stat_pair(a,y+24,"Total Tokens",v);
    stat_pair(a,y+48,"Input Cached",rf_ratio(s->read,s->input).text);
    snprintf(buf,sizeof buf,"%s replies · %s compactions",rf_count(s->responses).text,rf_count(s->compactions).text);
    stat_label(a,buf,16,y+72,w-32,RF_CAPTION);
  }
  y+=104;
  activity_plot(a,pass,s,y); y+=202;
  if (pass->paint) {
    snprintf(buf,sizeof buf,"Delegations · %s Returned · Peak %s",rf_count(s->returned).text,rf_count(s->peak).text);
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
  y+=364;
  if (a->pane->session_managed) {
    if (pass->paint) {
      char value[48];
      stat_pair(a,y,"Input Cached",rf_ratio(s->read,s->input).text);
      stat_number(value,s->cost,1);
      stat_pair(a,y+27,!s->provider_costs ? "Estimated Cost" : s->provider_costs==s->cost_records ? "Reported Cost" : "Mixed Cost",value);
      stat_number(value,s->baseline,1); stat_pair(a,y+54,"OpenRouter Baseline",value);
      snprintf(value,sizeof value,"%s / %s",rf_count(s->priced).text,rf_count(s->prices).text);
      stat_pair(a,y+81,"Records Priced",value);
      stat_pair(a,y+108,"Missing Transcripts",rf_count(a->pane->stats.missing).text);
    }
    y+=140;
  }
  stats_models(a,pass,s,y,1);
}
static void stats_tools(App *a,const RFSummary *s,int y)
{
  int w=a->width;
  for (int i=SDL_max(0,(stats_top(a->pane)-y)/40);i<=s->tools && y+i*40<stats_bottom(a);i++) {
    const RFToolCount *t=i ? s->tool+i-1 : NULL;
    int pos=y+i*40,col=(w-28)/3;
    stat_label(a,!t ? "Total" : *t->name ? t->name : "Unknown",14,pos,col,i ? RF_DETAIL : RF_DETAIL_TITLE);
    stat_right(a,rf_count(t ? t->calls : s->calls).text,14+col,pos,col,a->theme->ink);
    int64_t errors=t ? t->errors : s->errors;
    stat_right(a,rf_count(errors).text,14+2*col,pos,col,errors>0 ? a->theme->brass : a->theme->ink);
    rf_fill(a->renderer,(SDL_Rect){14,pos+30,w-28,1},a->theme->edge);
  }
}
static void stats_agents(App *a,RFControls *pass,const RFSummary *s,int y)
{
  Pane *p=a->pane;
  int w=a->width;
  if (pass->paint) {
    char title[96];
    snprintf(title,sizeof title,"%s %s  ·  %s",rf_count(p->stats.agents).text,p->stats.agents==1 ? "Agent" : "Agents",rank_names[p->agent_order]);
    stat_label(a,title,16,y,w-32,RF_CAPTION);
  }
  y+=30;
  for (int i=SDL_max(0,(stats_top(p)-y)/STATS_AGENT_HEIGHT);i<p->stats.agents && y+i*STATS_AGENT_HEIGHT<stats_bottom(a);i++) {
    RFAgentCount *r=p->stats.agent+i;
    int pos=y+STATS_AGENT_HEIGHT*i;
    SDL_Rect box={10,pos,w-20,118};
    if (*r->key) stats_hit(a,pass,ELEM_ROWS+i,box);
    if (!pass->paint) continue;
    rf_round_fill(&a->ui,box,a->theme->plate,8,0);
    char buf[240],v[48],cost[48],tokens[48],duration[48];
    char kind[RF_TITLE_SIZE];
    floor_task_title(kind,r->kind);
    snprintf(buf,sizeof buf,"%03d  %s%s",r->badge,*kind ? kind : r->id,r->badge==1 ? (*kind || *r->id ? " · Lead" : "Lead") : "");
    stat_label(a,buf,18,pos+7,w-158,RF_SIGNAL);
    if (p->agent_order==5) chart_time(v,sizeof v,r->start);
    else if (p->agent_order==2) duration_text(v,sizeof v,r->duration);
    else stat_number(v,r->rank,p->agent_order==0);
    stat_right(a,*r->key ? v : "No transcript",w-136,pos+7,118,a->theme->brass);
    char assignment[RF_TITLE_SIZE];
    floor_task_title(assignment,r->title);
    stat_label(a,assignment,18,pos+31,w-36,RF_DETAIL);
    stat_number(cost,r->cost,1); stat_number(tokens,r->tokens,0); duration_text(duration,sizeof duration,r->duration);
    stat_number(v,(double)r->errors,0);
    snprintf(buf,sizeof buf,"%s · %s tokens",cost,tokens);
    stat_label(a,buf,18,pos+55,w-36,RF_FOOTNOTE);
    snprintf(buf,sizeof buf,"%s · %s calls · %s errors",duration,rf_count(r->calls).text,v);
    stat_label(a,buf,18,pos+76,w-36,RF_FOOTNOTE);
    double f=0,n=0;
    if (p->agent_order==5 && s->duration>0 && r->start && r->duration>=0) {
      f=fmax(0,fmin(1,(double)(r->start-s->first)/s->duration)); n=(double)r->duration/s->duration;
    } else if (p->agent_order!=5 && p->stats.agent[0].rank>0) n=r->rank/p->stats.agent[0].rank;
    if (n>0) rf_fill(a->renderer,(SDL_Rect){18+(int)(f*(w-36)),pos+103,SDL_max(2,(int)(fmin(n,1-f)*(w-36))),4},a->theme->signal);
  }
}
static void stats_order_menu(App *a,RFControls *pass,SDL_Rect anchor)
{
  Pane *p=a->pane;
  int agents=p->stats_tab==3;
  RFMenuItem items[6]={0};
  RFMenu menu={.items=items,.count=agents ? 6 : 2,.focus=agents ? p->agent_order : p->tool_order,.below=1};
  for (int i=0;i<menu.count;i++) items[i]=(RFMenuItem){.id=ELEM_STATS_SORT+i,
    .title=agents ? rank_names[i] : i ? "Most Errors" : "Most Calls",
    .checked=i==menu.focus,.separator=i==4};
  choice_menu(a,pass,anchor,&menu,206);
}
static void dashboard(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  int w=a->width,top=stats_top(p);
  SDL_Rect frame={0,0,w,a->height};
  if (pass->paint) rf_fill(a->renderer,frame,a->theme->soot);
  int managed=p->session_managed;
  if (managed) {
    if (pass->paint) nav_heading(a,frame,"Statistics",heading_box(a).x,16,"All Agents");
    if (a->multi) header_button(a,pass,0,ELEM_BACK,"Close detail");
    else rf_control(pass,(RFControl){.id=ELEM_BACK,.frame=back_box(),.title="< Back",.style=RF_NAVIGATION});
  } else modal_header(a,pass,frame,*p->title ? p->title : "Untitled Session",ELEM_STATCLOSE,0,0,"Statistics");
  if (!p->stats_ready) {
    if (pass->paint) rf_label(&a->ui,p->stats_loading ? "Loading statistics…" : "Statistics unavailable. Close and retry.",20,85,w-40,2,RF_DETAIL);
    return;
  }
  const RFTab tabs[]={{"Overview",0},{"Usage",0},{"Tools",1},{"Agents",1}};
  SDL_Rect anchor={0};
  if (managed) anchor=rf_tab_bar(pass,(SDL_Rect){0,NAV_BAR_H,w,44},ELEM_STATS_TAB,tabs,4,p->stats_tab);
  else for (int i=0;i<4;i++) floor_tab(pass,ELEM_STATS_TAB+i,i*w/4,NAV_BAR_H+2,w/4,tabs[i].title,i==p->stats_tab,0);
  if (p->stats_menu && !pass->paint) {
    pass->result=0;
    stats_order_menu(a,pass,anchor);
    return;
  }
  if (!managed && p->stats_tab==3) for (int i=0;i<6;i++)
    floor_tab(pass,ELEM_STATS_SORT+i,i%3*w/3,NAV_BAR_H+45+i/3*41,w/3,rank_names[i],p->agent_order==i,0);
  if (p->stats_tab==2) {
    if (!managed) for (int i=0;i<2;i++) floor_tab(pass,ELEM_STATS_SORT+i,i*w/2,NAV_BAR_H+46,w/2,i ? "Most Errors" : "Most Calls",p->tool_order==i,0);
    if (pass->paint) {
      int col=(w-28)/3;
      rf_label(&a->ui,!managed ? "Tool" : p->tool_order ? "Most Errors" : "Most Calls",14,top-26,col,1,RF_ACCENT);
      stat_right(a,"Calls",14+col,top-26,col,a->theme->brass);
      stat_right(a,"Errors",14+2*col,top-26,col,a->theme->brass);
    }
  }
  if (!managed && p->stats_tab==1) {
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
  if (p->stats_menu) stats_order_menu(a,pass,anchor);
}
// @relation(RF-SW-HELM-024, scope=range_end)
#endif
