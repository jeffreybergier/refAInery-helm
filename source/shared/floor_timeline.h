#ifndef RF_FLOOR_TIMELINE_H
#define RF_FLOOR_TIMELINE_H
/* Only display copies of assignments change. Match the prototype's ASCII
 * word boundaries; preserve identifiers, mixed case and the branch main. */
static void floor_task_title(char out[RF_TITLE_SIZE],const char *raw)
{
  const char *const small[]={"a","an","and","as","at","but","by","for","in","of","on","or","the","to","with"};
  snprintf(out,RF_TITLE_SIZE,"%s",raw);
  for (char *p=out;*p;) {
    char *begin=p;
    while ((*p>='A' && *p<='Z') || (*p>='a' && *p<='z') || (*p>='0' && *p<='9') || *p=='_') ++p;
    if (begin==p) { ++p; continue; }
    size_t length=(size_t)(p-begin);
    if (strspn(begin,"abcdefghijklmnopqrstuvwxyz")!=length || (length==4 && !strncmp(begin,"main",4))) continue;
    int minor=0;
    if (begin!=out && *p) for (size_t i=0;i<SDL_arraysize(small);i++)
      if (strlen(small[i])==length && !strncmp(begin,small[i],length)) { minor=1; break; }
    if (!minor) *begin=(char)(*begin-'a'+'A');
  }
}

// @relation(RF-SW-HELM-023, scope=range_start, role=Implementation)
static SDL_Rect timeline_box(const App *a)
{ return (SDL_Rect){42,detail_top(a)-48,a->width-108,46}; }

static void floor_fold_tick(App *a,Uint32 now)
{
  Pane *p=a->pane;
  if (!p->fold_moving) return;
  double t=SDL_min(1.,(now-p->fold_start)/170.);
  int target=p->folded ? FLOOR_OPTIONS : 0;
  p->fold_offset=target+(int)round((p->fold_from-target)*(1-t)*(1-t));
  p->fold_moving=t<1;
  a->dirty=1;
}

static void floor_fold(App *a,int hide)
{
  Pane *p=a->pane;
  p->fold_travel=0;
  if (p->folded==hide) return;
  p->folded=hide; p->fold_from=p->fold_offset;
  p->fold_moving=1; p->fold_start=SDL_GetTicks();
  if (!a->animate_feedback) floor_fold_tick(a,p->fold_start+170);
  a->dirty=1;
}

static void floor_travel(App *a,int delta)
{
  Pane *p=a->pane;
  if (!floor_controls(a) || p->scrubbing || !delta) return;
  if ((delta>0)!=(p->fold_travel>0)) p->fold_travel=0;
  p->fold_travel+=delta;
  if (abs(p->fold_travel)>=14) floor_fold(a,delta>0);
}

static void floor_seek(App *a,int x)
{
  Pane *p=a->pane;
  SDL_Rect b=timeline_box(a);
  RFFloorTimeline *r=&p->timeline;
  if (!r->peak || b.w<2) return;
  double fraction=SDL_max(0.,SDL_min(1.,(x-b.x)/(double)(b.w-1)));
  long row=rf_group_seek(r,r->start+(int64_t)((r->end-r->start)*fraction));
  if (row>=0 && row<r->count) {
    RowCtx ctx={.app=a};
    RFListModel model=make_model(&ctx);
    rf_list_scroll_to(&p->lv,&model,area_height(a),rf_list_y(&p->lv,row,CHAT_ESTIMATE));
    a->dirty=1;
  }
}

/* Use the same bounds for the hit target, rounded plate and ink center.
 * A pending tier locks input without changing the committed selection. */
typedef enum { CHIP_ACTION, CHIP_TAB, CHIP_TIER, CHIP_PICKER } FloorChip;
static const char *const floor_orders[]={"Oldest First","Newest First"};
static void floor_chip_detail(RFControls *pass,RFControl c,int size,FloorChip kind,const char *detail)
{
  c.style=RF_CUSTOM;
  RFState state=rf_control(pass,c);
  RFUIContext *ui=pass->paint;
  if (!ui) return;
  SDL_Rect b=c.frame;
  b.x+=pass->dx;
  const RFTheme *t=ui->theme;
  SDL_Color fill=c.selected || state!=RF_STATE_NORMAL ? t->edge : t->plate;
  SDL_Color ink=kind==CHIP_ACTION || kind==CHIP_PICKER || c.selected ? t->brass : t->ink;
  if (c.disabled && kind!=CHIP_TIER) ink=t->dim;
  rf_round_fill(ui,b,fill,7,0);
  if (kind==CHIP_PICKER) {
    rf_icon(ui,RF_ICON_CARET,b.x+b.w-12,b.y+b.h/2,ink);
    b.x+=20; b.w-=40; /* Ellipsize symmetrically, clear of the caret. */
  }
  if (detail && *detail) {
    b.h/=2;
    rf_center_label(ui,(SDL_Rect){b.x,b.y+b.h,b.w,b.h},detail,11,t->ink);
  }
  rf_center_label(ui,b,c.title,size,ink);
}

static void floor_chip(RFControls *pass,RFControl c,int size,FloorChip kind)
{
  floor_chip_detail(pass,c,size,kind,NULL);
}

static void floor_timeline(App *a,RFControls *pass)
{
  static const char *const tiers[]={"1 Goal","2 Chat","3 Activity","4 Thinking"};
  Pane *p=a->pane;
  int w=a->width,dx=pass->dx,top=NAV_BAR_H-p->fold_offset;
  const RFTheme *theme=a->theme;
  SDL_Rect box=timeline_box(a);
  int y=top;
  if (y>=NAV_BAR_H) {
    const char *number=!strncmp(p->agent_id,"agent-",6) ? p->agent_id+6 : p->agent_id;
    char name[RF_TITLE_SIZE],participant[RF_TITLE_SIZE+RF_SMALL_SIZE+2];
    floor_task_title(name,*p->participant ? p->participant : "Agent");
    snprintf(participant,sizeof participant,"%s%s%s",name,*number ? " " : "",number);
    const char *who=p->access.tip ? "Pinned" : p->lead_only ? participant : "All Agents";
    int order_width=(w-16)*3/7;
    char progress[64]="";
    if (p->tier==1 && p->access.spawned>0)
      snprintf(progress,sizeof progress,"%d/%d %s Done",p->access.done,p->access.spawned,
               p->access.spawned==1 ? "Agent" : "Agents");
    floor_chip_detail(pass,(RFControl){.id=ELEM_AGENTS,.frame={6,y,w-16-order_width,34},.title=who},12,CHIP_PICKER,progress);
    floor_chip(pass,(RFControl){.id=ELEM_MORE,.frame={w-6-order_width,y,order_width,34},
      .title=floor_orders[!!p->newest]},12,CHIP_PICKER);
  }
  y+=36;
  if (y>=NAV_BAR_H) for (int i=0;i<4;i++) {
    int left=i*(w-8)/4,right=(i+1)*(w-8)/4;
    floor_chip(pass,(RFControl){.id=ELEM_TIER1+i,.frame={left+6,y,right-left-4,36},
      .title=tiers[i],.selected=p->tier==i+1,.disabled=p->tier_pending!=0},w<360 ? 12 : 13,CHIP_TIER);
  }
  RFState fold=rf_control(pass,(RFControl){.id=ELEM_FOLD,.frame={2,box.y,38,44},.style=RF_CUSTOM,
    .title=p->folded ? "Show Controls" : "Hide Controls"});
  rf_control(pass,(RFControl){.id=ELEM_TIMELINE,.frame=box,.title="Timeline",.style=RF_CUSTOM});
  floor_chip(pass,(RFControl){.id=ELEM_TOOL0+3,.frame={w-62,box.y+3,56,38},.title="Stats"},12,CHIP_ACTION);
  if (!pass->paint) return;
  SDL_Rect disclosure={dx+6,box.y+3,32,38};
  rf_round_fill(&a->ui,disclosure,fold==RF_STATE_NORMAL ? theme->plate : theme->edge,7,0);
  rf_center_label(&a->ui,disclosure,p->folded ? "+" : "−",20,theme->brass);
  box.x+=dx;
  const RFFloorTimeline *r=&p->timeline;
  int row=rf_list_index(&p->lv,(int)p->lv.pos,CHAT_ESTIMATE);
  long slot=p->count-1-row-p->win_first;
  int64_t stamp=slot>=0 && slot<p->win_n ? p->win_entries[slot].occurred_ms : 0;
  int marker=stamp && r->start ? (int)(RF_TIME_BINS*((double)stamp-r->start)/((double)r->end-r->start+1)) : -1;
  char label[128],begin[12]="",end[24]="";
  if (r->peak) {
    struct tm left=chat_time(r->start),right=chat_time(r->end);
    strftime(begin,sizeof begin,"%H:%M",&left);
    strftime(end,sizeof end,"%H:%M %Z",&right);
  }
  snprintf(label,sizeof label,"%s%s%s  ·  %ld%s",begin,r->peak ? "–" : "",end,r->count,r->pending ? " · Partial" : "");
  if (p->can_queue && (p->writing || *p->draft || p->steer))
    snprintf(label,sizeof label,"%s · %s",p->steer ? "Steer" : "Reply To",*p->agent_id ? p->agent_id : "This Session");
  else if (p->tier==1 && *p->access.status && !p->folded) {
    char state[RF_TITLE_SIZE];
    floor_task_title(state,p->access.status);
    snprintf(label,sizeof label,"%.64s · %s%s%s%s",state,begin,r->peak ? "–" : "",r->peak ? end : "Goal",r->pending ? " · Partial" : "");
  }
  else if (p->folded && p->tier>=1 && p->tier<=4)
    snprintf(label,sizeof label,"%s · %s · %ld%s",p->lead_only ? p->agent_id : "All Agents",tiers[p->tier-1],r->count,r->pending ? " · Partial" : "");
  rf_center_label(&a->ui,(SDL_Rect){box.x,box.y,box.w,17},label,11,theme->dim);
  for (int i=0;i<RF_TIME_BINS;i++) {
    int x=box.x+i*box.w/RF_TIME_BINS;
    int h=i==marker ? 26 : r->bins[i] ? 2+(int)(21*sqrt((double)r->bins[i]/r->peak)) : 1;
    int width=box.x+(i+1)*box.w/RF_TIME_BINS-x-1;
    rf_fill(a->renderer,(SDL_Rect){x,box.y+44-h,SDL_max(1,width),h},i==marker ? theme->brass : i<marker ? theme->signal : theme->dim);
  }
}
// @relation(RF-SW-HELM-023, scope=range_end)
#endif
