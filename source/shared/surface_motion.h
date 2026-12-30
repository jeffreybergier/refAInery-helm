#ifndef RF_SURFACE_MOTION_H
#define RF_SURFACE_MOTION_H

/* Only the top surface participates. Model offsets stay in bounds; excess
 * pixels are presentation-only, never a negative row or database cursor. */
static int surface_id(const App *a,const RFPresentation *layer)
{
  if (layer==&a->overlay) return app_layer(a);
  const Pane *p=a->pane;
  int kind=pane_layer(p);
  if (kind==PRESENT_GOAL && p->list_menu) return PRESENT_MENU;
  return kind;
}

static int surface_rows(App *a,int kind,int *first,int *stride)
{
  Pane *p=a->pane;
  *first=0;
  *stride=1;
  switch (kind) {
    case PRESENT_TEXT:
      *first=p->reader.scroll+p->reader.pending_scroll;
      /* The unlaid tail is not an edge. reader_scroll extends it in slices. */
      return !p->reader.doc.serial || p->reader.doc.flow ? INT_MAX : reader_limit(&p->reader,reader_height(a));
    case PRESENT_STATS: *first=p->stats_scroll; return stats_max(a);
    case PRESENT_FLOOR:
      *first=p->panel.first; *stride=FLOOR_STRIDE;
      return SDL_max(0,p->panel.total-floor_capacity(a));
    case PRESENT_GOAL: {
      GoalLayout g=goal_layout(a);
      *first=g.first; *stride=44;
      return g.visible ? g.rows-g.visible : 0;
    }
    case PRESENT_MENU: {
      int n=menu_count(p),space=a->height-24;
      if (!n) return 0;
      *stride=SDL_min(RF_CELL_HEIGHT,SDL_max(44,space/n));
      int cap=SDL_max(1,space / *stride);
      *first=SDL_max(0,p->menu_focus-cap+1);
      return SDL_max(0,n-cap);
    }
    case PRESENT_AGENTS:
      *first=p->agent_first; *stride=RF_CELL_HEIGHT;
      return SDL_max(0,p->agent_count-agent_capacity(a));
    case PRESENT_PACKS: {
      int cols=picker_columns(a),assets=p->picker_view==2;
      long count=assets ? p->picker_asset_total : p->picker_pack_total;
      *stride=picker_stride(a);
      *first=(int)((assets ? p->asset_first : p->pack_first)/cols);
      return (int)fmax(0,ceil((double)count/cols)-picker_row_cap(a)/cols);
    }
    case PRESENT_SYNC: return a->sync_overflow;
    default: return 0;
  }
}

static void surface_apply(App *a,RFPresentation *layer)
{
  RFTouch *t=&layer->touch;
  Pane *p=a->pane;
  int first,stride,rows=surface_rows(a,t->kind,&first,&stride);
  t->limit=(double)rows*stride;
  int pos=(int)fmin(INT_MAX,round(t->view.pos));
  int row=SDL_max(0,SDL_min(rows,pos/stride));
  t->shift=pos-row*stride;
  if (t->kind==PRESENT_SYNC || t->kind==PRESENT_MENU) t->shift=pos;
  if (t->kind==PRESENT_TEXT) {
    if (first!=row) reader_scroll(&p->reader,a->width,reader_height(a),row-first);
    if (!p->reader.doc.flow) {
      t->limit=surface_rows(a,t->kind,&first,&stride);
      t->shift=pos-p->reader.scroll;
    }
  } else if (t->kind==PRESENT_STATS) p->stats_scroll=row;
  else if (t->kind==PRESENT_FLOOR && row!=first) { p->panel.first=row; floor_reload(a); }
  else if (t->kind==PRESENT_GOAL) p->goal_first=row;
  else if (t->kind==PRESENT_AGENTS) p->agent_first=row;
  else if (t->kind==PRESENT_PACKS && row!=first) {
    long *index=p->picker_view==2 ? &p->asset_first : &p->pack_first;
    *index=(long)row*picker_columns(a);
    picker_refresh(a);
  }
  a->dirty=1;
}

static void surface_press(App *a,RFPresentation *layer,int y,Uint32 now)
{
  RFTouch *t=&layer->touch;
  int kind=surface_id(a,layer),first,stride;
  int rows=surface_rows(a,kind,&first,&stride);
  if (t->kind!=kind) *t=(RFTouch){0};
  t->limit=(double)rows*stride;
  if (!t->active && kind==PRESENT_MENU) t->shift=first*stride;
  if (kind==PRESENT_MENU || kind==PRESENT_SYNC) t->view.pos=t->shift;
  else t->view.pos=(double)first*stride+t->shift;
  if (!t->view.fling && t->view.pos>t->limit) {
    t->view.pos=t->limit;
    t->shift=(kind==PRESENT_MENU || kind==PRESENT_SYNC) ? (int)t->limit : 0;
  }
  t->kind=kind;
  t->active=t->down=1;
  t->start=t->last=y;
  t->dragged=0;
  t->stop=t->view.fling;
  rf_list_press(&t->view,t->view.pos,now);
}

static void surface_move(App *a,RFPresentation *layer,int y,Uint32 now)
{
  RFTouch *t=&layer->touch;
  if (!t->down || surface_id(a,layer)!=t->kind) return;
  rf_scroll_move(&t->view,t->last-y,t->limit,now);
  t->last=y;
  t->dragged=1;
  surface_apply(a,layer);
}

static void surface_release(App *a,RFPresentation *layer,Uint32 now)
{
  RFTouch *t=&layer->touch;
  t->down=0;
  rf_scroll_release(&t->view,t->limit,now);
  t->tick=SDL_GetTicks();
  a->dirty=1;
}

static void surface_tick(App *a,RFPresentation *layer,Uint32 now)
{
  RFTouch *t=&layer->touch;
  if (!t->active) return;
  if (t->kind!=surface_id(a,layer)) { *t=(RFTouch){0}; return; }
  if (!t->view.fling) return;
  double dt=fmin(RF_SCROLL_MAX_DT,(now-t->tick)/1000.);
  t->tick=now;
  if (dt>0 && rf_scroll_step(&t->view,t->limit,dt)) surface_apply(a,layer);
}
#endif
