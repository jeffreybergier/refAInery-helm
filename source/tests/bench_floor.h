#include "bench_floor_fixture.h"

static int bench_floor_list(const App *app)
{
  const Pane *p=app->pane;
  if (!sessions_mode(app)) return 0;
  const RFUnit *first=p->smodel.units;
  if (p->q.scope==RF_SCOPE_MANAGED)
    return p->smodel.count==BENCH_GOALS && p->count==BENCH_GOALS && first->has_session &&
      !strcmp(first->key,BENCH_GOAL) && !strcmp(first->session_key,BENCH_ROOT) &&
      !strcmp(first->title,"Basalt observatory field survey");
  return p->q.scope==RF_SCOPE_PI && p->smodel.count==BENCH_PI_SESSIONS &&
    p->count==BENCH_PI_SESSIONS && first->has_session && !strcmp(first->session_key,BENCH_PI) &&
    !strcmp(first->title,"Synthetic Pi field journal");
}

static int bench_goals(App *app)
{ return app->pane->q.scope==RF_SCOPE_MANAGED && bench_floor_list(app); }

static int bench_sessions(App *app)
{ return app->pane->q.scope==RF_SCOPE_PI && bench_floor_list(app); }

static int bench_floor_menu(App *app)
{
  return app->pane->workspace==FLOOR_MENU && app->pane->count==4;
}

static int bench_chat(App *app)
{
  const Pane *p=app->pane;
  if (p->module!=RF_FLOOR || p->screen!=DETAIL || !p->session_detail || !p->session_managed ||
      p->request_only || strcmp(p->thread,BENCH_ROOT) || strcmp(p->request_id,BENCH_GOAL) ||
      p->tier!=2) return 0;
#ifdef RF_BENCH_EXTRAS
  /* The seeded delegate response belongs only to the child. */
  if (!p->lead_only || p->count!=BENCH_MESSAGES || p->win_first || !p->win_n ||
      strcmp(p->win_entries[0].id,BENCH_MESSAGE) || p->win_entries[0].doc_state!=RF_DOC_READY) return 0;
#else
  if (p->count!=BENCH_MESSAGES) return 0;
#endif
  RFRange visible=rf_list_range(&p->lv,area_height(app),row_height(app),total_rows(app));
  RFRange rows=rf_rows_span(RF_ROWS_ENTRIES,(size_t)p->count,visible);
  if (!bench_window_contains(rows,p->win_first,p->win_n)) return 0;
#ifdef RF_BENCH_EXTRAS
  return rows.first==0 && rows.end>=2;
#else
  return p->win_entries[rows.first-(size_t)p->win_first].doc_state==RF_DOC_READY;
#endif
}

#ifdef RF_BENCH_LARGE
static int bench_large_transcript(App *app, int worker)
{
  const Pane *p=app->pane;
  if (p->module!=RF_FLOOR || p->screen!=DETAIL || !p->session_detail || p->session_managed!=worker ||
      strcmp(p->thread,worker ? BENCH_CHILD : BENCH_PI) || p->count!=(worker ? LARGE_ROUNDS : LARGE_PI_ROWS)) return 0;
  RFRange rows=rf_rows_span(RF_ROWS_ENTRIES,(size_t)p->count,
    rf_list_range(&p->lv,area_height(app),row_height(app),total_rows(app)));
  if (!bench_window_contains(rows,p->win_first,p->win_n)) return 0;
  for (size_t i=rows.first;i<rows.end;i++) {
    int n=(int)p->count-(int)i;
    char id[48];
    if (worker) snprintf(id,sizeof id,"bench-message-%03d",(n-1)*BENCH_PARTICIPANTS+2);
    else snprintf(id,sizeof id,"pi-note-%04d",n);
    const RFEntry *e=&p->win_entries[i-(size_t)p->win_first];
    if (strcmp(e->id,id) || e->doc_state!=RF_DOC_READY) return 0;
  }
  return 1;
}
static int bench_worker(App *app) { return bench_large_transcript(app,1); }
static int bench_pi(App *app) { return bench_large_transcript(app,0); }
#else
static int bench_pi(App *app)
{
  const Pane *p=app->pane;
  return p->module==RF_FLOOR && p->screen==DETAIL && p->session_detail && !p->session_managed &&
    !strcmp(p->thread,BENCH_PI) && p->count==1 && p->win_n==1 &&
    !strcmp(p->win_entries[0].id,"bench-pi-note") &&
    !strcmp(p->win_entries[0].text,"Station logs verified independently.");
}

#endif

static int bench_tiers(App *app)
{
  return bench_chat(app) && app->pane->tier_open;
}

#if defined(RF_BENCH_LARGE) || defined(RF_BENCH_EXTRAS)
static int bench_delegate_point(App *app,SDL_Rect *out)
{
  Pane *p=app->pane;
  for (int i=0;i<p->lv.measured;i++) {
    int row=(int)p->lv.first+i, slot=p->count-row-1-p->win_first;
    if (slot<0 || slot>=p->win_n) continue;
    RFEntry *e=p->win_entries+slot;
    if (strcmp(e->agent_ref,"review") || floor_mine(e)) continue;
    int top=list_top(app)+rf_list_y(&p->lv,row,CHAT_ESTIMATE)-(int)p->lv.pos;
    *out=floor_badge(chat_bubble(&p->lv,i,0,app->width,top),0);
    if (out->y>=list_top(app) && out->y+out->h<=list_top(app)+list_height(app)) return 1;
  }
  return 0;
}
#endif

static int bench_markdown(App *app)
{
  const Pane *p=app->pane;
  const RFReader *r=&p->reader;
  const RFMarkdown *d=&r->doc;
  if (!bench_chat(app) || !r->text || strcmp(r->selection,BENCH_MESSAGE) ||
      strcmp(r->source,BENCH_ROOT) || r->state!=RF_DOC_READY || !d->has_pieces ||
      d->frame!=app->frame || d->incomplete || d->nblocks<6*BENCH_SECTIONS ||
      !d->blocks[0].heading) return 0;
  /* The entire body is parsed, but only a prefix has row geometry. Verify
   * the authored tail and structure without extending the layout. */
  const char *title=rf_md_copy(d,0),*tail=rf_md_copy(d,d->nblocks-1);
  if (!title || !tail || strcmp(title,BENCH_HEADING) || strcmp(tail,BENCH_TAIL)) return 0;
  int table=0,code=0;
  for (int i=1; i<16; ++i) {
    table |= d->blocks[i].cols>0;
    code |= d->blocks[i].code;
  }
  if (!table || !code) return 0;

  /* Readiness also requires painted text in the reader viewport, not just
   * parsed blocks or a modal that is still below the screen. */
  int bottom=SDL_min(reader_height(app),app->height-p->presentation.offset);
  int end=SDL_min(d->rows,(bottom-READER_TOP+r->scroll)/RF_MD_LINE);
  for (int i=rf_md_first(d,r->scroll/RF_MD_LINE); i<d->count && d->runs[i].row<end; ++i)
    if (d->runs[i].n>0) return 1;
  return 0;
}

static int bench_markdown_top(App *app)
{ return !app->pane->reader.scroll && bench_markdown(app); }

static int bench_markdown_point(App *app, SDL_Rect *out)
{
  const Pane *p=app->pane;
  for (int j=0; j<p->win_n; ++j) {
    const RFMarkdown *d=p->documents+j;
    if (strcmp(p->win_entries[j].id,BENCH_MESSAGE) || p->win_entries[j].doc_state!=RF_DOC_READY ||
        !d->serial || d->frame!=app->frame) continue;
    SDL_Rect area={0,list_top(app),app->width,list_height(app)},body;
    if (!SDL_IntersectRect(&area,&d->box,&body)) return 0;
    /* Use a real, visible document block. Reject any link or other row. */
    int id=ELEM_ROWS+(int)(p->count-1-p->win_first-j);
    int x=body.x+body.w/2;
    for (int y=body.y+8; y<body.y+body.h; y+=12) {
      if (hit(app,x,y)!=id) continue;
      RFDocTap tap=document_target(app,x,y,id);
      if (tap.serial==d->serial && (tap.run<0 || !d->runs[tap.run].url)) {
        *out=(SDL_Rect){x,y,1,1};
        return 1;
      }
    }
  }
  return 0;
}
