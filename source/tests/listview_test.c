#include "listview.h"

#include <stdio.h>
#include <stdlib.h>

static long f_count(void *ctx) { return *(long *)ctx; }
static int f_rh(void *ctx) { (void)ctx; return 40; }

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
  long count = 100;
  RFListModel model = { &count, f_count, f_rh, f_draw };
  RFListView view;
  const int area = 400;
  const double max = 100 * 40 - area; /* 3600 */
  int i;

  rf_list_reset(&view);
  CHECK(rf_list_max(&view, &model, area) == max);

  view.first = 2;
  view.measured = 2;
  view.offset[1] = 220;
  view.offset[2] = 240;
  CHECK(rf_list_max(&view, &model, area) == max + 160);
  CHECK(rf_list_row_at(&view, &model, 0, 299, area) == 2);
  CHECK(rf_list_row_at(&view, &model, 0, 300, area) == 3);
  CHECK(rf_list_row_at(&view, &model, 0, 320, area) == 4);
  rf_list_reset(&view);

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

  printf("listview: rubber-band, spring settle, bar fade and row mapping "
         "passed\n");
  return 0;
}