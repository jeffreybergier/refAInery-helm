#ifndef RF_BENCH_LIST_VIEWPORT_H
#define RF_BENCH_LIST_VIEWPORT_H

typedef struct {
  int first, end, window, missing, wrong, marks;
} BenchViewport;

static BenchViewport deep_list_rows(const App *app)
{
  RFListView scratch;
  const RFListView *shown=list_presented(app,&scratch);
  int height=list_height(app), rh=row_height(app), pos=(int)shown->pos;
  RFRange drawn=rf_list_range(shown,height,rh,total_rows(app));
  /* The range iterator can include a fully clipped row at either edge. */
  while (drawn.first<drawn.end && rf_list_y(shown,(long)drawn.first+1,rh)<=pos) ++drawn.first;
  while (drawn.first<drawn.end && rf_list_y(shown,(long)drawn.end-1,rh)>=pos+height) --drawn.end;
  /* A complete but clamped viewport has not delivered the requested rows. */
  return (BenchViewport){.first=(int)drawn.first,.end=(int)drawn.end,
    .missing=drawn.first==drawn.end || shown->pos!=app->pane->lv.pos};
}

#endif
