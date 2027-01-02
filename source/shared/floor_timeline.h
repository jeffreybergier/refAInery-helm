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
{
  int trailing=a->pane->access.root ? 78 : RF_BAR_MARGIN;
  return (SDL_Rect){RF_BAR_MARGIN,NAV_BAR_H,a->width-RF_BAR_MARGIN-trailing,46};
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

static const char *const floor_orders[]={"Oldest First","Newest First"};
static const char *const floor_tiers[]={"1 Goal","2 Chat","3 Activity","4 Thinking"};

/* Give the read label more room than the short View selector. */
static SDL_Rect transcript_slot(const App *a,int index)
{
  SDL_Rect row=toolbar_box(a);
  if (!a->pane->access.root) return rf_bar_slot(row,index-1,2);
  /* Minimum widths at 320, sharing any extra width across all slots. */
  static const int widths[]={92,82,49,65};
  for (int i=0;i<4;i++) row.w-=widths[i];
  SDL_Rect b=rf_bar_slot(row,index,4);
  for (int i=0;i<index;i++) b.x+=widths[i];
  b.w+=widths[index];
  return b;
}

static void floor_timeline(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  const RFTheme *theme=a->theme;
  SDL_Rect box=timeline_box(a);
  int size=p->access.root && a->width<360 ? 11 : 12;
  if (p->access.root) {
    rf_control(pass,(RFControl){.id=ELEM_TOOL0,.title="Mark as Read",.frame=transcript_slot(a,0),
      .style=RF_BUTTON,.size=size,.disabled=!p->access.goal_unread || !*p->list_cursor});
    rf_control(pass,(RFControl){.id=ELEM_MORE,.title="Actions",.frame=transcript_slot(a,3),
      .style=RF_SELECTOR,.size=size,.disabled=!p->can_wrap && !p->can_cancel});
  }
  const char *tier=p->tier_pending ? "Tier…" : floor_tiers[p->tier>=1 && p->tier<=4 ? p->tier-1 : 1];
  rf_control(pass,(RFControl){.id=ELEM_TIER,.title=tier,.frame=transcript_slot(a,1),
    .style=RF_SELECTOR,.size=size,.disabled=!!p->tier_pending,.selected=p->tier_open});
  rf_control(pass,(RFControl){.id=ELEM_VIEW,.title="View",.frame=transcript_slot(a,2),
    .style=RF_SELECTOR,.size=size,.selected=!!p->list_menu});
  rf_control(pass,(RFControl){.id=ELEM_TIMELINE,.frame=box,.title="Timeline",.style=RF_CUSTOM});
  if (p->access.root) {
    int x=box.x+box.w;
    SDL_Rect link={x,box.y,a->width-x,box.h};
    RFState state=rf_control(pass,(RFControl){.id=ELEM_TOOL0+3,.frame=link,.title="Stats",.style=RF_CUSTOM});
    if (pass->paint) {
      SDL_Color ink=state==RF_STATE_NORMAL ? theme->brass : theme->ink;
      link.x+=pass->dx;
      rf_fill(a->renderer,(SDL_Rect){link.x+4,link.y+6,1,link.h-12},theme->edge);
      rf_icon(&a->ui,RF_ICON_INLINE_NEXT,link.x+link.w-12,link.y+link.h/2,ink);
      link.x+=6; link.w-=24;
      rf_center_label(&a->ui,link,"Stats",15,ink);
    }
  }
  if (!pass->paint) return;
  box.x+=pass->dx;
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
  char state[RF_TITLE_SIZE];
  floor_task_title(state,p->access.status);
  snprintf(label,sizeof label,"%.32s%s%s%s%s · %ld%s",state,*state ? " · " : "",begin,r->peak ? "–" : "",end,r->count,r->pending ? " · Partial" : "");
  if (p->can_queue && (p->writing || *p->draft))
    snprintf(label,sizeof label,"%s · %s",p->steer ? "Steer" : "Reply To",*p->agent_id ? p->agent_id : "This Session");
  else if (p->activity_line) strcpy(label,"Loading First Delegation…");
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
