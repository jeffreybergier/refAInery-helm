#include "listview.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#define FRICTION 2.6
#define SPRING_K 170.0
#define SPRING_C 22.0
#define BOUNCE_REST 0.32
#define FLING_MIN 60.0
#define BAR_W 3
#define BAR_MIN 28
#define BAR_FADE_MS 270
#define BAR_MAX 110
#define ROW_STAGGER 1
#define BOUNCE_FRAMES 10

/* Low-overshoot back curve for the little settle when rows build in. */
static double ease_drop(double p)
{
  const double c1 = 0.7, c3 = c1 + 1.0;
  double q = p - 1.0;
  return 1.0 + c3 * q * q * q + c1 * q * q;
}

int rf_list_drop(int t)
{
  if (t <= 0) return 10;
  if (t >= BOUNCE_FRAMES) return 0;
  return (int)((1.0 - ease_drop((double)t / BOUNCE_FRAMES)) * 10.0);
}

/* Diminishing resistance past the ends, like pulling a rubber band. */
static double soft(double d) { return d * 120.0 / (120.0 + d) * 1.6; }

static double rubber(double pos, double max)
{
  if (pos > max) return max + soft(pos - max);
  if (pos < 0) return -soft(-pos);
  return pos;
}

static double list_max(const RFListModel *model, int area)
{
  double total = (double)model->count(model->ctx) *
                 (double)model->row_height(model->ctx);
  double max = total - area;
  return max > 0 ? max : 0;
}

void rf_list_reset(RFListView *view)
{
  memset(view, 0, sizeof *view);
}

double rf_list_max(const RFListView *view, const RFListModel *model, int area)
{
  (void)view;
  return list_max(model, area);
}

static int clamp_pos(const RFListView *view, const RFListModel *model, int area)
{
  return rf_scroll_clamp((int)view->pos, area, model->row_height(model->ctx),
                         (size_t)model->count(model->ctx));
}

void rf_list_scroll_to(RFListView *view, const RFListModel *model, int area,
                       double y)
{
  if (y > INT_MAX) y = INT_MAX;
  if (y < 0) y = 0;
  view->velocity = 0;
  view->fling = 0;
  view->pos = (double)rf_scroll_clamp((int)y, area,
                                      model->row_height(model->ctx),
                                      (size_t)model->count(model->ctx));
}

void rf_list_press(RFListView *view, double pos, unsigned now)
{
  view->velocity = 0;
  view->fling = 0;
  view->drag_anchor = pos;
  view->drag_total = 0;
  view->last_move = now;
}

void rf_list_move(RFListView *view, int dy, const RFListModel *model, int area,
                  unsigned now)
{
  view->drag_total += dy;
  view->pos = rubber(view->drag_anchor + view->drag_total,
                     list_max(model, area));
  unsigned dt = now - view->last_move;
  if (dt > 0) {
    double inst = (double)dy * 1000.0 / dt;
    view->velocity += (inst - view->velocity) * 0.35;
  }
  view->last_move = now;
}

void rf_list_release(RFListView *view, const RFListModel *model, int area)
{
  double max = list_max(model, area);
  view->fling = view->pos < 0.0 || view->pos > max ||
    fabs(view->velocity) >= FLING_MIN;
  if (!view->fling) view->velocity = 0;
}

int rf_list_physics(RFListView *view, const RFListModel *model, int area,
                    double dt)
{
  if (!view->fling) return 0;
  double max = list_max(model, area);
  double pos = view->pos;
  double v = view->velocity;
  if (pos < 0.0 || pos > max) {
    double target = pos < 0.0 ? 0.0 : max;
    double a = -SPRING_K * (pos - target) - SPRING_C * v;
    v += a * dt;
    pos += v * dt;
    if (fabs(pos - target) < 0.5 && fabs(v) < 8.0) {
      pos = target;
      v = 0;
      view->fling = 0;
    }
  } else {
    v -= v * FRICTION * dt;
    double next = pos + v * dt;
    if ((v > 0 && next > max) || (v < 0 && next < 0)) {
      pos = v > 0 ? max : 0;
      v = -v * BOUNCE_REST;
      if (fabs(v) < 40) {
        v = 0;
        view->fling = 0;
      }
    } else {
      pos = next;
    }
    if (fabs(v) < 6.0 && pos >= 0 && pos <= max) {
      v = 0;
      view->fling = 0;
    }
  }
  view->velocity = v;
  view->pos = pos;
  return 1;
}

int rf_list_bar_tick(RFListView *view, int active, unsigned now)
{
  int before = view->bar;
  if (active) {
    view->bar = BAR_MAX;
  } else if (before) {
    if (view->bar_active) view->bar_released = now;
    unsigned age = now - view->bar_released;
    view->bar = age >= BAR_FADE_MS ? 0 : BAR_MAX * (BAR_FADE_MS - age) / BAR_FADE_MS;
  }
  view->bar_active = active;
  return before != view->bar;
}

void rf_list_draw(const RFListView *view, const RFListModel *model,
                  SDL_Renderer *renderer, const RFTheme *theme, int top,
                  int width, int area, int dx, int anim, double exitp)
{
  long total = model->count(model->ctx);
  if (total <= 0) return;
  int rh = model->row_height(model->ctx);
  SDL_Rect clip = { 0, top, width, area };
  (void)SDL_RenderSetClipRect(renderer, &clip);
  RFRange range = rf_visible((int)view->pos, area, rh, (size_t)total);
  model->ensure(model->ctx, (int)range.first, (int)range.end);
  for (long i = (long)range.first; i < (long)range.end; ++i) {
    int y = top + (int)i * rh - (int)view->pos;
    if (anim >= 0) {
      y += rf_list_drop(anim - (int)i * ROW_STAGGER);
    } else if (exitp >= 0.0) {
      double p = exitp * 1.5 - (double)i * 0.04;
      if (p > 0.0) {
        if (p > 1.0) p = 1.0;
        y += (int)(p * p * 8.0);
      }
    }
    model->draw_row(model->ctx, renderer, theme, (int)i, y, width, dx);
  }
  (void)SDL_RenderSetClipRect(renderer, NULL);
}

void rf_list_bar(const RFListView *view, const RFListModel *model,
                 SDL_Renderer *renderer, const RFTheme *theme, int top,
                 int width, int area)
{
  long total = model->count(model->ctx);
  if (!view->bar || total <= 0) return;
  int rh = model->row_height(model->ctx);
  double max = list_max(model, area);
  if (max <= 0) return;
  int track = area - 8;
  int len = (int)((double)area / ((double)total * rh) * track);
  if (len < BAR_MIN) len = BAR_MIN;
  if (len > track) len = track;
  double p = view->pos;
  if (p < 0) p = 0;
  if (p > max) p = max;
  int y = top + 4 + (int)(p / max * (track - len));
  int x = width - BAR_W - 3;
  SDL_Color tint = theme->ink;
  tint.a = (Uint8)view->bar;
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  rf_fill(renderer, (SDL_Rect){ x + 1, y, 1, len }, tint);
  rf_fill(renderer, (SDL_Rect){ x, y + 1, BAR_W, len - 2 }, tint);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

int rf_list_row_at(const RFListView *view, const RFListModel *model, int top,
                   int y, int area)
{
  int rh = model->row_height(model->ctx);
  if (rh <= 0) return -1;
  long i = (long)clamp_pos(view, model, area) + y - top;
  if (i < 0) return -1;
  i /= rh;
  return i < model->count(model->ctx) ? (int)i : -1;
}