#ifndef RF_LISTVIEW_H
#define RF_LISTVIEW_H

#include <SDL.h>

#include "theme.h"
#include "viewport.h"

/* Prepared data for a scrollable list. All callbacks take an opaque ctx.
 * The caller prepares visible rows; the list owns scroll physics, clipping,
 * row order and the indicator. Row heights are uniform per list. */
typedef struct {
  void *ctx;
  long (*count)(void *ctx);
  int (*row_height)(void *ctx);
  void (*draw_row)(void *ctx, SDL_Renderer *renderer, const RFTheme *theme,
                   int row, int y, int width, int dx);
} RFListModel;

/* Scroll state and indicator for one list view. */
typedef struct {
  double pos, velocity;
  int fling, bar, bar_active;
  int continuous; /* Relative input or physics since the last chat preparation. */
  unsigned bar_released;
  double drag_anchor, drag_total;
  unsigned last_move, pressed_at;
  double carry, sample;
  int last_anchor; /* Allow the final section to reach the top, even in a short list. */
  /* Measured prefix sums for a bounded window. Outside this
   * interval use the model estimate; snapshots copy the geometry by value. */
  long first;
  int measured, offset[73], bubble[72], flags[72], day[72], date[72], name[72];
} RFListView;

int rf_list_y(const RFListView *view, long row, int estimate);
long rf_list_index(const RFListView *view, int y, int estimate);
RFRange rf_list_range(const RFListView *view, int area, int estimate, size_t count);

void rf_list_reset(RFListView *view);
double rf_list_max(const RFListView *view, const RFListModel *model, int area);
void rf_list_scroll_to(RFListView *view, const RFListModel *model, int area,
                       double y);
/* Scalar bounds for non-list surfaces; zero is a valid elastic range. */
void rf_scroll_move(RFListView *view, int dy, double max, unsigned now);
void rf_scroll_release(RFListView *view, double max, unsigned now);
int rf_scroll_step(RFListView *view, double max, double dt);
void rf_list_press(RFListView *view, double pos, unsigned now);
void rf_list_move(RFListView *view, int dy, const RFListModel *model, int area,
                  unsigned now);
void rf_list_release(RFListView *view, const RFListModel *model, int area);
/* Fling friction, edge bounce and spring-back, in real seconds. Returns 1
 * when the position changed. */
int rf_list_physics(RFListView *view, const RFListModel *model, int area,
                    double dt);
/* Hold the indicator while `active`, fade it out when idle. Returns 1 when
 * the alpha changed. */
int rf_list_bar_tick(RFListView *view, int active, unsigned now);
/* Rows stay fixed within the pane. Only Back uses the sink-out effect
 * (`exitp` is 0..1 on the outgoing screen, -1 otherwise). */
void rf_list_draw(const RFListView *view, const RFListModel *model,
                  SDL_Renderer *renderer, const RFTheme *theme, int top,
                  int width, int area, int dx, double exitp);
/* Indicator geometry, empty when idle. */
SDL_Rect rf_list_bar(const RFListView *view,const RFListModel *model,int top,int width,int area);
/* Display row under y inside the content band, or -1. */
int rf_list_row_at(const RFListView *view, const RFListModel *model, int top,
                   int y, int area);

#endif