#ifndef RF_DASHBOARD_H
#define RF_DASHBOARD_H
#include <SDL2_gfxPrimitives.h>

/* The same logical coordinates drive rendering, tapping, and scroll extent. */
static int stats_top(const Pane *p) { return p->stats_ready && p->stats.combined ? 96 : 58; }
static int stats_height(const Pane *p)
{
  const RFSummary *s = &p->stats.scope[p->stats_scope];
  return 486 + (s->spans ? 64 + 26*s->spans : 0) + s->rows*25 +
    (p->stats_scope ? 42 + 44*p->stats.agents : 0) + (s->truncated || p->stats.truncated ? 26 : 0);
}
static int stats_max(const App *app)
{
  const Pane *p = app->pane;
  return p->stats_ready ? (int)fmax(0, stats_top(p) + stats_height(p) - app->height) : 0;
}
static void stats_move(App *app, int delta)
{
  Pane *p = app->pane;
  p->stats_scroll = (int)fmin(stats_max(app), fmax(0, p->stats_scroll + delta));
  app->dirty = 1;
}
static void duration_text(char *out, size_t cap, int64_t ms)
{
  long long sec = ms / 1000;
  if (ms < 0) snprintf(out, cap, "—");
  else if (sec >= 3600) snprintf(out, cap, "%lldh %lldm", sec/3600, sec/60%60);
  else if (sec >= 60) snprintf(out, cap, "%lldm %llds", sec/60, sec%60);
  else if (ms && !sec) snprintf(out, cap, "%lld ms", (long long)ms);
  else snprintf(out, cap, "%llds", sec);
}
static void chart_time(char *out, size_t cap, int64_t ms)
{
  if (!ms) { snprintf(out,cap,"—"); return; }
  struct tm t = chat_time(ms);
  strftime(out,cap,"%H:%M:%S",&t);
}
static void stats_label(App *app, const char *text, int x, int y, int width, RFTextStyle style)
{
  if (y+24 > stats_top(app->pane) && y < app->height)
    rf_label(&app->ui,text,x,y,width,1,style);
}
static void stats_hit(App *app, RFControls *pass, int id, SDL_Rect box)
{
  int top = stats_top(app->pane);
  if (box.y < top) { box.h -= top-box.y; box.y = top; }
  if (box.y+box.h > app->height) box.h = app->height-box.y;
  if (box.h > 0) rf_control(pass,(RFControl){.id=id,.frame=box,.style=RF_CUSTOM});
}
static void activity_plot(App *app, RFControls *pass, const RFSummary *s, int y)
{
  Pane *p = app->pane;
  const RFTheme *t = app->theme;
  int width = app->width-48, peak = 1;
  char text[160], start[24], end[24];
  if (pass->paint) {
    stats_label(app,"ACTIVITY",20,y,114,RF_ACCENT);
    stats_label(app,"Replies",app->width-170,y,76,RF_SIGNAL);
    stats_label(app,"Tool calls",app->width-95,y,80,RF_ACCENT);
    rf_fill(app->renderer,(SDL_Rect){16,y+25,width+16,113},t->dark);
    if (!s->buckets) stats_label(app,"No recorded activity buckets",30,y+71,width-12,RF_CAPTION);
    else for (int i=0;i<3;++i) rf_fill(app->renderer,(SDL_Rect){24,y+36+i*41,width,1},t->edge);
  }
  for (int i=0;i<s->buckets;++i) {
    const RFBucket *b = &s->activity[i];
    if (b->responses > peak) peak = b->responses;
    if (b->calls > peak) peak = b->calls;
  }
  for (int i=0;i<s->buckets;++i) {
    const RFBucket *b = &s->activity[i];
    int x = 24 + width*i/s->buckets, step = 24 + width*(i+1)/s->buckets - x;
    stats_hit(app,pass,ELEM_BUCKET+i,(SDL_Rect){x,y+25,step,113});
    if (!pass->paint) continue;
    if (i == p->bucket) rf_fill(app->renderer,(SDL_Rect){x,y+26,step,111},t->edge);
    int bar = (int)fmin(14,(step-3)/2), center = x+step/2;
    int h = (int)ceil(80.0*b->responses/peak), k = (int)ceil(80.0*b->calls/peak);
    if (h) rf_fill(app->renderer,(SDL_Rect){center-bar-1,y+118-h,bar,h},t->signal);
    if (k) rf_fill(app->renderer,(SDL_Rect){center+1,y+118-k,bar,k},t->brass);
    if (b->errors || b->compactions || b->spawns || b->returns)
      rf_fill(app->renderer,(SDL_Rect){center-3,y+125,6,6},b->errors ? (SDL_Color){232,110,90,255} : t->dim);
  }
  if (!pass->paint || !s->buckets) return;
  if (p->bucket >= 0 && p->bucket < s->buckets) {
    const RFBucket *b = &s->activity[p->bucket];
    chart_time(start,sizeof start,s->first ? s->first + p->bucket*s->width : 0);
    snprintf(text,sizeof text,"%s   ·   %d replies   ·   %d calls",start,b->responses,b->calls);
    stats_label(app,text,22,y+143,width+6,RF_SIGNAL);
    snprintf(text,sizeof text,"%d errors · %d compactions · %d spawns · %d returns",b->errors,b->compactions,b->spawns,b->returns);
    stats_label(app,text,22,y+162,width+6,RF_FOOTNOTE);
  } else {
    chart_time(start,sizeof start,s->first);
    chart_time(end,sizeof end,s->first && s->duration >= 0 ? s->first+s->duration : 0);
    stats_label(app,start,24,y+143,80,RF_CAPTION);
    stats_label(app,end,app->width-88,y+143,76,RF_CAPTION);
    stats_label(app,"Tap a bar to inspect",app->width/2-61,y+143,130,RF_CAPTION);
    snprintf(text,sizeof text,"Peak %d   ·   Squares mark events, red marks errors",peak);
    stats_label(app,text,22,y+162,width+6,RF_FOOTNOTE);
  }
}

static void token_plot(App *app, const RFSummary *s, int y)
{
  if (y > app->height || y+150 < stats_top(app->pane)) return;
  const RFTheme *t = app->theme;
  SDL_Color colors[] = {t->signal,t->brass,{130,170,229,255},{206,147,201,255}};
  const char *names[] = {"Input", "Output", "Cache read", "Cache write"};
  double total = 0, used = 0;
  int partial = 0;
  for (int i=0;i<4;++i) { total += fmax(0,s->tokens[i]); partial |= s->tokens[i] >= 0 && s->partial[i]; }
  stats_label(app,"TOKEN MIX",20,y,150,RF_ACCENT);
  int cx = 76, cy = y+82;
  filledCircleRGBA(app->renderer,cx,cy,51,t->edge.r,t->edge.g,t->edge.b,255);
  for (int i=0;i<4;++i) {
    SDL_Color c = colors[i];
    double amount = s->tokens[i];
    if (amount > 0) {
      int from = (int)round(360*used/total);
      used += amount;
      int to = (int)round(360*used/total);
      if (to-from == 360) filledCircleRGBA(app->renderer,cx,cy,51,c.r,c.g,c.b,255);
      else if (to>from) filledPieRGBA(app->renderer,cx,cy,51,from-90,to-90,c.r,c.g,c.b,255);
    }
    int row = y+31+i*26;
    rf_fill(app->renderer,(SDL_Rect){144,row+4,9,9},c);
    stats_label(app,names[i],160,row,83,RF_CAPTION);
    char text[48] = "—";
    if (amount >= 0) snprintf(text,sizeof text,"%.0f%s",amount,s->partial[i] ? "*" : "");
    stats_label(app,text,241,row,app->width-251,RF_DETAIL);
  }
  filledCircleRGBA(app->renderer,cx,cy,34,t->soot.r,t->soot.g,t->soot.b,255);
  char sum[32] = "—";
  if (total >= 1000000) snprintf(sum,sizeof sum,"%.1fM",total/1000000);
  else if (total >= 1000) snprintf(sum,sizeof sum,"%.1fk",total/1000);
  else if (total > 0 || s->tokens[0] == 0) snprintf(sum,sizeof sum,"%.0f",total);
  stats_label(app,sum,cx-(int)strlen(sum)*4,cy-9,65,RF_DETAIL_TITLE);
  if (partial) stats_label(app,"* Partial coverage",144,y+134,170,RF_FOOTNOTE);
}

static void dashboard(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  const RFTheme *t = app->theme;
  const RFStatistics *stats = &p->stats;
  const RFSummary *s = &stats->scope[p->stats_scope];
  int w = app->width, top = stats_top(p), paint = !!pass->paint;
  char text[192];
  if (paint) {
    rf_fill(app->renderer,(SDL_Rect){0,0,w,app->height},t->soot);
    rf_label(&app->ui,"SESSION STATISTICS",18,19,w-165,1,w < 365 ? RF_ACCENT : RF_PANEL_TITLE);
  }
  if (app->multi) header_button(app,pass,0,ELEM_STATCLOSE,"CLOSE");
  else rf_button(pass,ELEM_STATCLOSE,stats_close_box(app),"CLOSE");
  if (!p->stats_ready) {
    if (paint) rf_label(&app->ui,p->stats_loading ? "Loading statistics…" : "Statistics unavailable. Close and retry.",20,85,w-40,2,RF_DETAIL);
    return;
  }
  if (stats->combined) for (int i=0;i<2;++i)
    rf_control(pass,(RFControl){.id=i ? ELEM_COMBINED : ELEM_SINGLE,.title=i ? "All agents" : "This agent",
      .selected=i==p->stats_scope,.frame={16+i*(w-28)/2,53,(w-36)/2,34}});
  SDL_Rect clip = {0,top,w,app->height-top};
  if (paint) SDL_RenderSetClipRect(app->renderer,&clip);
  int y = top - (int)fmin(stats_max(app),p->stats_scroll);
  if (paint) {
    rf_fill(app->renderer,(SDL_Rect){16,y+2,w-32,76},t->plate);
    duration_text(text,sizeof text,s->duration);
    stats_label(app,text,26,y+10,106,RF_HEADLINE);
    snprintf(text,sizeof text,"%d replies   ·   %d calls",s->responses,s->calls);
    stats_label(app,text,138,y+13,w-158,RF_SIGNAL);
    snprintf(text,sizeof text,"Records: %d",s->records);
    stats_label(app,text,26,y+46,110,RF_CAPTION);
    if (s->cost < 0) snprintf(text,sizeof text,"Cost: not recorded");
    else snprintf(text,sizeof text,"Cost: $%.3f%s",s->cost,s->cost_partial ? " · partial" : "");
    stats_label(app,text,138,y+46,w-158,RF_CAPTION);
  }
  y += 94;
  activity_plot(app,pass,s,y);
  y += 192;
  if (s->spans) {
    if (paint) stats_label(app,"SUBAGENTS    /    SPAWN → RETURN",20,y,w-40,RF_ACCENT);
    y += 26;
    for (int i=0;i<s->spans;++i, y+=26) {
      const RFSpan *span = &s->delegation[i];
      stats_hit(app,pass,ELEM_SPAN+i,(SDL_Rect){16,y,w-32,26});
      if (!paint || y+26<top || y>=app->height) continue;
      int left = w*2/5, len = w-left-26;
      stats_label(app,span->title,20,y+4,left-28,i==p->span ? RF_SIGNAL : RF_CAPTION);
      rf_fill(app->renderer,(SDL_Rect){left,y+12,len,1},t->edge);
      if (!s->first || s->duration <= 0) continue;
      int a = left+(int)(len*fmin(1,fmax(0,(double)(span->start-s->first)/s->duration)));
      int b = left+(int)(len*fmin(1,fmax(0,(double)(span->end-s->first)/s->duration)));
      if (span->start && span->end && b>a) rf_fill(app->renderer,(SDL_Rect){a,y+11,b-a,3},t->signal);
      if (span->start) rf_fill(app->renderer,(SDL_Rect){a-1,y+7,3,11},t->brass);
      if (span->end) rf_fill(app->renderer,(SDL_Rect){b-3,y+9,7,7},t->signal);
    }
    if (paint && p->span >= 0 && p->span < s->spans) {
      const RFSpan *d = &s->delegation[p->span];
      char a[24], b[24]; chart_time(a,sizeof a,d->start); chart_time(b,sizeof b,d->end);
      snprintf(text,sizeof text,"%s → %s   ·   %s",a,b,d->title);
      stats_label(app,text,20,y+6,w-40,RF_SIGNAL);
    } else if (paint) stats_label(app,"Tap a task to inspect its timing",20,y+6,w-40,RF_CAPTION);
    y += 38;
  }
  if (paint) token_plot(app,s,y);
  y += 160;
  if (paint) stats_label(app,"MODELS  /  TOOLS",20,y,w-40,RF_ACCENT);
  y += 25;
  if (paint && !s->rows) stats_label(app,"No breakdown recorded",20,y,w-40,RF_CAPTION);
  for (int i=0;i<s->rows;++i,y+=25) if (paint) stats_label(app,s->breakdown[i],20,y,w-40,RF_DETAIL);
  if (p->stats_scope) {
    y += 18;
    snprintf(text,sizeof text,"AGENTS    /    %d missing transcripts",stats->missing);
    if (paint) stats_label(app,text,20,y,w-40,RF_ACCENT);
    y += 24;
    for (int i=0;i<stats->agents;++i,y+=44) {
      if (*stats->agent[i].key) stats_hit(app,pass,ELEM_MEMBER+i,(SDL_Rect){16,y,w-32,44});
      if (!paint || y+44<top || y>=app->height) continue;
      int x = 20 + (int)fmin(4,stats->agent[i].depth)*10;
      stats_label(app,stats->agent[i].title,x,y,w-x-26,RF_DETAIL);
      double n = stats->agent[i].tokens;
      if (n>=0) snprintf(text,sizeof text,"%s  ·  %.0f tokens",stats->agent[i].id,n);
      else snprintf(text,sizeof text,"%s  ·  No token record",stats->agent[i].id);
      stats_label(app,text,x,y+19,w-x-26,RF_CAPTION);
    }
  }
  if (paint) {
    if (s->truncated || stats->truncated) stats_label(app,"Showing a limited breakdown",20,y,w-40,RF_CAPTION_ALERT);
    if (stats_max(app)>0) {
      int h = clip.h*clip.h/stats_height(p);
      rf_fill(app->renderer,(SDL_Rect){w-6,top+(clip.h-h)*p->stats_scroll/stats_max(app),3,h},t->brass);
    }
    SDL_RenderSetClipRect(app->renderer,NULL);
  }
}
#endif
