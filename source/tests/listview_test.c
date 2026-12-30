#include "listview.h"
#include "motion.h"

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

  /* Preserve the integer-pixel entrance and staggered quadratic exit. */
  CHECK(rf_list_drop(-1) == 10 && rf_list_drop(2) == 4 && rf_list_drop(10) == 0);
  CHECK(rf_motion_row_exit(.5, 0) == 4);
  CHECK(rf_motion_row_exit(.5, 5) == 2);
  CHECK(rf_motion_row_exit(.5, 30) == 0 && rf_motion_row_exit(1., 0) == 8);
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
  rf_list_press(&view, 0, 10);
  rf_list_move(&view, 60, &model, area, 10);
  rf_list_release(&view, &model, area);
  CHECK(view.fling && view.velocity > 0);
  rf_list_reset(&view);
  double previous=0;
  for (int n=0;n<4;n++) {
    unsigned start=100+n*80;
    rf_list_press(&view,view.pos,start);
    rf_list_move(&view,48,&model,area,start+32);
    rf_list_release(&view,&model,area);
    CHECK(view.velocity>previous && view.velocity<=10000);
    previous=view.velocity;
    rf_list_physics(&view,&model,area,.048);
  }
  rf_list_press(&view,view.pos,440);
  rf_list_move(&view,-48,&model,area,472);
  rf_list_release(&view,&model,area);
  CHECK(view.velocity<0 && -view.velocity<previous);
  rf_list_press(&view,view.pos,480);
  rf_scroll_move(&view,-60,max,500);
  rf_scroll_release(&view,max,700);
  CHECK(!view.fling && !view.velocity);
  /* Zero range still yields in both directions. Re-grabbing a stretched
   * surface must not apply resistance to the same distance twice. */
  for (int sign=-1;sign<=1;sign+=2) {
    rf_list_reset(&view);
    rf_list_press(&view,0,100);
    rf_scroll_move(&view,sign*60,0,116);
    double pull=view.pos*sign;
    CHECK(pull>0 && pull<60);
    rf_scroll_release(&view,0,120);
    rf_list_press(&view,view.pos,130);
    rf_scroll_move(&view,sign,0,146);
    CHECK(view.pos*sign>=pull && view.pos*sign<=pull+1);
    rf_scroll_release(&view,0,150);
    for (int n=0;n<150 && view.fling;n++) rf_scroll_step(&view,0,.016);
    CHECK(view.pos==0 && !view.fling);
  }
  rf_list_reset(&view);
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

  /* Coast for half a second at different frame rates. */
  for (int frames = 15; frames <= 60; frames *= 2) {
    rf_list_scroll_to(&view, &model, area, 1000);
    view.velocity = 1000;
    rf_list_release(&view, &model, area);
    for (i = 0; i < frames; ++i) rf_list_physics(&view, &model, area, 0.5 / frames);
    CHECK(view.pos > 1315 && view.pos < 1317);
    CHECK(view.velocity > 366 && view.velocity < 369);
  }

  /* Impact from inside the list must not start another fling inward. */
  for (int dir = -1; dir <= 1; dir += 2) {
    double edge = dir < 0 ? 0 : max;
    rf_list_scroll_to(&view, &model, area, edge - dir * 10);
    view.velocity = dir * 3000;
    rf_list_release(&view, &model, area);
    rf_list_physics(&view, &model, area, 0.016);
    CHECK(dir * (view.pos - edge) > 0);
    for (i = 0; i < 60 && view.fling; ++i) {
      rf_list_physics(&view, &model, area, 0.016);
      CHECK(dir * (view.pos - edge) >= 0);
    }
    CHECK(!view.fling && view.pos == edge && view.velocity == 0);
  }

  /* Release while already stretched. */
  rf_list_reset(&view);
  rf_list_press(&view, max, 0);
  rf_list_move(&view, -4000, &model, area, 200); /* flick past the top */
  rf_list_release(&view, &model, area);
  CHECK(view.fling && view.pos < 0);
  for (i = 0; i < 2000 && view.fling; ++i) rf_list_physics(&view, &model, area, 0.016);
  CHECK(!view.fling && view.pos == 0);

  printf("listview: rubber-band, spring settle, bar fade and row mapping "
         "passed\n");
  return 0;
}