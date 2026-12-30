#include "listview.h"
#include "motion.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#define BAR_W 3
#define BAR_MIN 28

int rf_list_drop(int phase)
{
  if (phase <= 0) return RF_ROW_DROP;
  if (phase >= RF_ROW_PHASES) return 0;
  double progress = rf_motion_row_entry((double)phase / RF_ROW_PHASES);
  return (int)((1. - progress) * RF_ROW_DROP);
}

static double rubber(double pos, double max)
{
  if (pos > max) return max + rf_motion_rubber(pos - max);
  if (pos < 0) return -rf_motion_rubber(-pos);
  return pos;
}

int rf_list_y(const RFListView *v, long row, int h)
{
  long n = row - v->first;
  if (n < 0) n = 0;
  if (n > v->measured) n = v->measured;
  double y = (double)(row - n) * h + v->offset[n];
  return y > INT_MAX ? INT_MAX : (int)y;
}

long rf_list_index(const RFListView *v, int y, int h)
{
  if (y <= 0 || h <= 0) return 0;
  int delta = y - rf_list_y(v, v->first, h);
  if (delta < 0) return y / h;
  int lo = 0, hi = v->measured;
  if (delta >= v->offset[hi]) return v->first + hi + (delta - v->offset[hi]) / h;
  while (hi - lo > 1) {
    int mid = (hi + lo) / 2;
    if (v->offset[mid] > delta) hi = mid; else lo = mid;
  }
  return v->first + lo;
}

RFRange rf_list_range(const RFListView *v, int area, int h, size_t count)
{
  if (!v->measured) return rf_visible((int)v->pos, area, h, count);
  size_t first = (size_t)rf_list_index(v, (int)v->pos, h);
  size_t end = (size_t)rf_list_index(v, (int)fmin(INT_MAX, v->pos + area), h) + 1;
  return (RFRange){first < count ? first : count, end < count ? end : count};
}

static double list_max(const RFListView *view, const RFListModel *model, int area)
{
  double total = rf_list_y(view, model->count(model->ctx), model->row_height(model->ctx));
  double max = total - area;
  return max > 0 ? max : 0;
}

void rf_list_reset(RFListView *view)
{
  memset(view, 0, sizeof *view);
}

double rf_list_max(const RFListView *view, const RFListModel *model, int area)
{
  return list_max(view, model, area);
}

static int clamp_pos(const RFListView *view, const RFListModel *model, int area)
{
  return (int)fmax(0, fmin(view->pos, list_max(view, model, area)));
}

void rf_list_scroll_to(RFListView *view, const RFListModel *model, int area,
                       double y)
{
  if (y > INT_MAX) y = INT_MAX;
  if (y < 0) y = 0;
  view->velocity = 0;
  view->fling = 0;
  view->continuous = 0;
  view->pos = fmin(y, list_max(view, model, area));
}

void rf_list_press(RFListView *view, double pos, unsigned now)
{
  view->carry = view->fling ? view->velocity : 0;
  view->velocity = view->sample = 0;
  view->fling = 0;
  view->drag_anchor = pos;
  view->drag_total = 0;
  view->pressed_at = view->last_move = now;
}

void rf_list_move(RFListView *view, int dy, const RFListModel *model, int area,
                  unsigned now)
{
  rf_scroll_move(view,dy,list_max(view,model,area),now);
}

void rf_scroll_move(RFListView *view, int dy, double max, unsigned now)
{
  if (!dy) return;
  if (view->last_move==view->pressed_at && !view->drag_total) {
    double edge=fmax(0,fmin(max,view->drag_anchor));
    double excess=view->drag_anchor-edge;
    if (excess && fabs(excess)<RF_SCROLL_RUBBER_LIMIT)
      view->drag_anchor=edge+copysign(rf_motion_unrubber(fabs(excess)),excess);
  }
  view->continuous = 1;
  view->drag_total += dy;
  view->pos = rubber(view->drag_anchor + view->drag_total,max);
  unsigned dt = now - view->last_move;
  if (dt > 100 || dy * view->carry < 0) view->carry = 0;
  if (dt > 100 || dy * view->velocity < 0) view->velocity = 0;
  /* SDL may deliver several moves with one timestamp. */
  view->sample += dy;
  if (dt < 4) return;
  double inst = view->sample * 1000. / dt;
  double weight = view->velocity ? RF_SCROLL_SAMPLE_WEIGHT : 1.;
  view->velocity += (inst - view->velocity) * weight;
  view->sample = 0;
  view->last_move = now;
}

void rf_list_release(RFListView *view, const RFListModel *model, int area)
{
  rf_scroll_release(view,list_max(view,model,area),view->last_move);
}

void rf_scroll_release(RFListView *view, double max, unsigned now)
{
  unsigned age = now - view->last_move;
  double v = view->velocity;
  if (view->sample && !v) v = view->sample * 1000. / fmax(16,age);
  if (age > 90) v = 0;
  if (now - view->pressed_at < 300 && v * view->carry > 0 && fabs(v) >= 180 &&
      view->pos > 0 && view->pos < max) v += RF_SCROLL_CARRY * view->carry;
  view->velocity = fmax(-RF_SCROLL_SPEED_LIMIT,fmin(RF_SCROLL_SPEED_LIMIT,v));
  view->fling = view->pos < 0.0 || view->pos > max ||
    fabs(view->velocity) >= RF_SCROLL_FLING_MIN;
  if (!view->fling) view->velocity = 0;
}

int rf_list_physics(RFListView *view, const RFListModel *model, int area,
                    double dt)
{
  return view->fling && rf_scroll_step(view,list_max(view,model,area),dt);
}

int rf_scroll_step(RFListView *view, double max, double dt)
{
  if (!view->fling) return 0;
  view->continuous = 1;
  double pos = view->pos;
  double v = view->velocity;
  double target = pos < 0 ? 0 : max;
  if (pos >= 0 && pos <= max) {
    /* Integrate exponential drag exactly, splitting the frame at impact. */
    double decay = exp(-RF_SCROLL_FRICTION * dt);
    double next = pos + v * (1 - decay) / RF_SCROLL_FRICTION;
    if (next >= 0 && next <= max) {
      view->pos = next;
      view->velocity = v * decay;
      if (fabs(view->velocity) < RF_SCROLL_COAST_STOP) {
        view->velocity = 0;
        view->fling = 0;
      }
      return 1;
    }
    target = next < 0 ? 0 : max;
    double impact = v - RF_SCROLL_FRICTION * (target - pos);
    dt += log(impact / v) / RF_SCROLL_FRICTION;
    pos = target;
    v = impact;
  }
  /* Critically damped return. Never turn a crossing into a new coast. */
  double offset = pos - target;
  v = fmax(-RF_SCROLL_IMPACT_LIMIT, fmin(RF_SCROLL_IMPACT_LIMIT, v));
  double step = (v + RF_SCROLL_SPRING * offset) * dt;
  double decay = exp(-RF_SCROLL_SPRING * dt);
  pos = target + (offset + step) * decay;
  v = (v - RF_SCROLL_SPRING * step) * decay;
  if ((pos - target) * offset < 0 || pos == target ||
      (fabs(pos - target) < RF_SCROLL_SNAP_DISTANCE && fabs(v) < RF_SCROLL_SPRING_STOP)) {
    pos = target;
    v = 0;
    view->fling = 0;
  }
  view->velocity = v;
  view->pos = pos;
  return 1;
}

int rf_list_bar_tick(RFListView *view, int active, unsigned now)
{
  int before = view->bar;
  if (active) {
    view->bar = RF_BAR_ALPHA;
  } else if (before) {
    if (view->bar_active) view->bar_released = now;
    view->bar = rf_motion_bar_alpha(now - view->bar_released);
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
  RFRange range = rf_list_range(view, area, rh, (size_t)total);
  for (long i = (long)range.first; i < (long)range.end; ++i) {
    int y = top + rf_list_y(view, i, rh) - (int)view->pos;
    if (anim >= 0) {
      y += rf_list_drop(anim - (int)i * RF_ROW_STAGGER);
    } else if (exitp >= 0.0) {
      y += rf_motion_row_exit(exitp, i);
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
  double max = list_max(view, model, area);
  if (max <= 0) return;
  int track = area - 8;
  int len = (int)((double)area / (max + area) * track);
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
  i = rf_list_index(view, (int)i, rh);
  return i < model->count(model->ctx) ? (int)i : -1;
}