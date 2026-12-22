#include "listview.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct {
  long count;
  int ensure_calls, fetches;
  int cov_first, cov_n;
} Fake;

static long f_count(void *ctx) { return ((Fake *)ctx)->count; }
static int f_rh(void *ctx) { (void)ctx; return 40; }

static void f_ensure(void *ctx, int first, int last)
{
  Fake *f = ctx;
  ++f->ensure_calls;
  if (f->cov_n > 0 && f->cov_first <= first &&
      f->cov_first + f->cov_n >= last)
    return;
  ++f->fetches;
  f->cov_first = first < 0 ? 0 : first;
  f->cov_n = last - f->cov_first > 100 ? 100 : last - f->cov_first;
}

static RFState f_state(void *ctx, int row)
{
  (void)ctx;
  (void)row;
  return RF_STATE_NORMAL;
}

static void f_draw(void *ctx, SDL_Renderer *renderer, const RFTheme *theme,
                   int row, int y, int width, int dx)
{
  (void)ctx;
  (void)renderer;
  (void)theme;
  (void)row;
  (void)y;
  (void)width;
  (void)dx;
}

#define CHECK(cond) do { \
  if (!(cond)) { fprintf(stderr, "listview: %s failed at line %d\n", \
                         #cond, __LINE__); exit(1); } \
} while (0)

int main(void)
{
  Fake fake = { .count = 100 };
  RFListModel model = { &fake, f_count, f_rh, f_ensure, f_state, f_draw };
  RFListView view;
  const int area = 400;
  const double max = 100 * 40 - area; /* 3600 */
  int i;

  rf_list_reset(&view);
  CHECK(rf_list_max(&view, &model, area) == max);

  /* Dragging past the bottom stretches with diminishing resistance. */
  rf_list_press(&view, 0, 0);
  rf_list_move(&view, 4000, &model, area, 100);
  CHECK(view.pos > max && view.pos < max + 400);
  rf_list_release(&view, &model, area);
  CHECK(view.fling);
  for (i = 0; i < 2000 && view.fling; ++i) rf_list_physics(&view, &model, area, 0.016);
  CHECK(!view.fling && view.pos == max);

  /* The indicator holds while active and fades to exactly zero when idle. */
  CHECK(rf_list_bar_tick(&view, 1, 10) && view.bar == 110);
  CHECK(!rf_list_bar_tick(&view, 1, 20));
  CHECK(!rf_list_bar_tick(&view, 0, 5000) && view.bar == 110);
  CHECK(rf_list_bar_tick(&view, 0, 5135) && view.bar == 55);
  CHECK(!rf_list_bar_tick(&view, 0, 5135));
  CHECK(rf_list_bar_tick(&view, 0, 5270) && view.bar == 0);
  CHECK(!rf_list_bar_tick(&view, 0, 10000));

  /* Row mapping uses the clamped position, not the stretched one. */
  view.pos = 0;
  CHECK(rf_list_row_at(&view, &model, 100, 120, area) == 0);
  CHECK(rf_list_row_at(&view, &model, 100, 499, area) == 9);
  CHECK(rf_list_row_at(&view, &model, 100, 500, area) == 10);
  CHECK(rf_list_row_at(&view, &model, 100, 100 + max + area, area) == -1);

  /* A fling that overshoots an end bounces and settles inside the range. */
  rf_list_reset(&view);
  rf_list_press(&view, max, 0);
  rf_list_move(&view, -4000, &model, area, 200); /* flick past the top */
  rf_list_release(&view, &model, area);
  CHECK(view.fling && view.pos < 0);
  for (i = 0; i < 2000 && view.fling; ++i) rf_list_physics(&view, &model, area, 0.016);
  CHECK(!view.fling && view.pos >= 0 && view.pos <= max);

  /* Ensure refetches only when the covered window no longer fits. */
  f_ensure(&fake, 0, 10);
  f_ensure(&fake, 0, 10);
  f_ensure(&fake, 2, 10);
  CHECK(fake.fetches == 1 && fake.ensure_calls == 3);
  f_ensure(&fake, 50, 60);
  CHECK(fake.fetches == 2);

  printf("listview: rubber-band, spring settle, bar fade and row mapping "
         "passed\n");
  return 0;
}