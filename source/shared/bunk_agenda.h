#ifndef RF_BUNK_AGENDA_H
#define RF_BUNK_AGENDA_H
// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
/* Count each visible occurrence on its replica-defined inclusive local days.
 * The source order also determines dot order. Neither a month change nor a
 * long fling should need to query or materialize all the events again. */
static int bunk_index(App *a,BunkView *v)
{
  BunkAgenda *g=&v->agenda;
  v->monday=bunk_number(a,"SELECT coalesce((SELECT monday FROM bunk_week WHERE singleton=1),0)",NULL);
  g->length=1+rf_date_distance(v->meta.first,v->meta.last);
  if (v->monday<0 || g->length<1 || g->length>4*366) return 0;
  g->dates=calloc((size_t)g->length,sizeof *g->dates);
  if (!g->dates) return 0;
  sqlite3_stmt *s=bunk_query(a,"SELECT c.id,color,first_day,last_day,count(*) FROM bunk_occurrences o "
    "JOIN bunk_calendars c ON c.id=o.parent WHERE" BUNK_VISIBLE
    " GROUP BY c.id,first_day,last_day ORDER BY c.id",NULL);
  if (!s) return 0;
  char previous[65]="";
  SDL_Color color={0};
  int rc,source=0;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    const char *id=bunk_text(s,0);
    if (strcmp(previous,id)) {
      sqlite3_snprintf(sizeof previous,previous,"%s",id);
      color=bunk_color(bunk_text(s,1),id);
      ++source;
    }
    RFCivil from=rf_date_parse(bunk_text(s,2)),to=rf_date_parse(bunk_text(s,3));
    if (!from.year || !to.year) break;
    int first=SDL_max(0,rf_date_distance(v->meta.first,from));
    int last=SDL_min(g->length-1,rf_date_distance(v->meta.first,to));
    sqlite3_int64 count=sqlite3_column_int64(s,4);
    for (int i=first;i<=last;i++) {
      if (count>INT_MAX/BUNK_AGENDA_ROW_H-2-g->events) { rc=SQLITE_TOOBIG; break; }
      BunkDate *d=&g->dates[i];
      g->events+=(int)count;
      d->count+=(int)count;
      if (d->source!=source && d->dots<4) d->colors[d->dots++]=color;
      d->source=source;
    }
    if (rc!=SQLITE_ROW) break;
  }
  sqlite3_finalize(s);
  if (rc!=SQLITE_DONE) return 0;
  if (!g->events) {
    int hidden=bunk_number(a,"SELECT EXISTS(SELECT 1 FROM bunk_calendars) AND NOT EXISTS("
      "SELECT 1 FROM bunk_calendars o WHERE NOT EXISTS(SELECT 1 FROM bunk_hidden h WHERE h.id=o.id))",NULL);
    if (hidden<0) return 0;
    g->hidden=hidden;
  }
  return 1;
}

/* All empty dates have zero extent except an explicitly requested stop.
 * Use the list's measured-row support for that one shorter, inert row. */
static void bunk_sections(Pane *p,int empty)
{
  BunkAgenda *g=&p->bunk.agenda;
  RFListView *lv=&p->lv;
  int rows=0,last=0;
  g->empty=empty;
  lv->first=lv->measured=0;
  for (int i=0;i<g->length;i++) {
    BunkDate *d=&g->dates[i];
    d->first=rows;
    if (i==empty) {
      lv->first=rows;
      lv->measured=1;
      lv->offset[1]=BUNK_EMPTY_H;
    }
    if (i==empty || d->count) last=rows;
    rows+=d->count+(i==empty);
  }
  lv->last_anchor=rf_list_y(lv,last,BUNK_AGENDA_ROW_H);
  p->count=rows;
  p->bunk.n=0;
}

static int bunk_section(const BunkAgenda *g,int row)
{
  int lo=0,hi=g->length;
  while (lo+1<hi) {
    int mid=(lo+hi)/2;
    if (g->dates[mid].first<=row) lo=mid; else hi=mid;
  }
  return lo;
}

static int bunk_grid_date(App *a,BunkView *v,RFCivil day)
{
  BunkAgenda *g=&v->agenda;
  v->days=rf_date_grid(day,v->monday,v->grid);
  if (!v->days) return 0;
  v->day=day;
  int start=rf_date_distance(v->meta.first,v->grid[0]);
  for (int i=0;i<v->days;i++) {
    v->dots[i]=0;
    if (start+i<0 || start+i>=g->length) continue;
    BunkDate *d=&g->dates[start+i];
    v->dots[i]=d->dots;
    memcpy(v->colors[i],d->colors,sizeof d->colors);
  }
  int cell=rf_date_distance(v->grid[0],day);
  SDL_Rect target=bunk_cell(a->width,a->height,v->days,cell);
  if (a->animate_feedback && g->marker.w && !SDL_RectEquals(&target,&g->marker)) {
    g->origin=g->marker;
    g->target=target;
    g->marked=SDL_GetTicks();
    g->marking=1;
  } else {
    g->marker=target;
    g->marking=0;
  }
  return 1;
}

static int bunk_position(App *a,const BunkView *v,const char *id);

static int bunk_seek(App *a,Pane *p,int reload)
{
  BunkView *v=&p->bunk;
  BunkAgenda *g=&v->agenda;
  RFListView *lv=&p->lv;
  if (!bunk_grid_date(a,v,v->day)) return 0;
  g->height=a->height;
  int requested=g->seek;
  g->seek=g->moving=0;
  lv->velocity=lv->fling=0;
  if (requested) { g->inset=0; g->anchor[0]=0; }
  if (!bunk_covered(v,v->day) || !g->events) {
    v->message=!bunk_covered(v,v->day) ? "Outside synced dates" :
      g->hidden ? "All calendars hidden" : "No visible events";
    p->count=0;
    g->empty=-1;
    lv->first=lv->measured=lv->last_anchor=0;
    lv->pos=0;
    v->n=0;
    return 1;
  }
  v->message=NULL;
  int index=rf_date_distance(v->meta.first,v->day);
  BunkDate *d=&g->dates[index];
  int empty=d->count ? -1 : index;
  /* A stop above the destination scrolls off naturally. Removing it before
   * the animation would make a jump to the very next event instantaneous. */
  if (!reload && requested && a->animate_feedback && d->count && g->empty>=0 && index>g->empty)
    empty=g->empty;
  double from=lv->pos;
  if (reload || !p->count || empty!=g->empty) {
    if (!reload && g->empty>=0 && from>=lv->first*BUNK_AGENDA_ROW_H+BUNK_EMPTY_H)
      from-=BUNK_EMPTY_H;
    bunk_sections(p,empty);
    if (empty>=0 && from>=lv->first*BUNK_AGENDA_ROW_H) from+=BUNK_EMPTY_H;
  }
  int top=rf_list_y(lv,d->first,BUNK_AGENDA_ROW_H);
  if (reload && *g->anchor && d->count) {
    int row=bunk_position(a,v,g->anchor);
    if (row>=0) g->inset=row*BUNK_AGENDA_ROW_H+fmod(g->inset,BUNK_AGENDA_ROW_H);
  }
  int extent=d->count ? d->count*BUNK_AGENDA_ROW_H : BUNK_EMPTY_H;
  int bottom=rf_list_y(lv,p->count,BUNK_AGENDA_ROW_H);
  int limit=SDL_max(lv->last_anchor,bottom-list_height(a));
  g->to=fmin(limit,top+fmin(g->inset,extent-1));
  /* A multi-year jump must not flash hundreds of unrelated dates. */
  int travel=2*list_height(a);
  g->from=fmax(0,fmin(limit,fmax(g->to-travel,fmin(from,g->to+travel))));
  g->moving=requested && a->animate_feedback && g->from!=g->to;
  g->started=SDL_GetTicks();
  lv->pos=g->moving ? g->from : g->to;
  return 1;
}

static int bunk_follow(App *a,Pane *p)
{
  BunkView *v=&p->bunk;
  BunkAgenda *g=&v->agenda;
  RFListView *lv=&p->lv;
  if (!p->count || g->moving) return 1;
  if (g->empty>=0) {
    int y=rf_list_y(lv,lv->first,BUNK_AGENDA_ROW_H);
    int passed=lv->first+1<p->count && lv->pos>=y+BUNK_EMPTY_H;
    if (passed || lv->pos+list_height(a)<=y) {
      if (passed) {
        lv->pos-=BUNK_EMPTY_H;
        lv->drag_anchor-=BUNK_EMPTY_H;
      }
      bunk_sections(p,-1);
    }
  }
  int row=SDL_min(p->count-1,rf_list_index(lv,(int)lv->pos,BUNK_AGENDA_ROW_H));
  int index=bunk_section(g,row);
  g->inset=fmax(0,lv->pos-rf_list_y(lv,g->dates[index].first,BUNK_AGENDA_ROW_H));
  RFCivil day=rf_date_add_days(v->meta.first,index);
  return !rf_date_compare(day,v->day) || bunk_grid_date(a,v,day);
}

static void bunk_agenda_tick(App *a,Pane *p,Uint32 now)
{
  BunkAgenda *g=&p->bunk.agenda;
  if (g->moving) {
    double t=a->animate_feedback ? fmin(1,(now-g->started)/300.) : 1;
    p->lv.pos=g->from+(g->to-g->from)*rf_ease_out_cubic(t);
    g->moving=t<1;
    a->dirty=1;
  }
  if (g->marking) {
    double t=a->animate_feedback ? fmin(1,(now-g->marked)/175.) : 1;
    double f=rf_ease_out_cubic(t);
    SDL_Rect r=g->origin,d=g->target;
    g->marker=(SDL_Rect){r.x+(int)round((d.x-r.x)*f),r.y+(int)round((d.y-r.y)*f),
      r.w+(int)round((d.w-r.w)*f),r.h+(int)round((d.h-r.h)*f)};
    g->marking=t<1;
    a->dirty=1;
  }
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
