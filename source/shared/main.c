#include "text.h"
#include "theme.h"
#include "viewport.h"
#include "store.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#define WIDTH 360
#define HEIGHT 640
#define HEAD 110
#define FOOT 68
#define CACHE 72
#define TEXT_LIMIT 3000
#define FADE_FRAMES 7
#define POP_FRAMES 10
#define SLIDE_FRAMES 10
#define BOUNCE_FRAMES 10
#define ROW_STAGGER 1
#define ENTER_MAX 32
#define WIN_ROWS 96
#define WIN_OVER 24
#define OUTBOX_MAX 8
#define FRICTION 2.6
#define SPRING_K 170.0
#define SPRING_C 22.0
#define BOUNCE_REST 0.32
#define FLING_MIN 60.0
#define BAR_W 3
#define BAR_MIN 28
#define BAR_FADE 16
#define BAR_MAX 110

/* Fixed-size window over SQLite rows. The row count comes from COUNT(*) and
 * only the visible cells are fetched, UITableView-style; the texture cache
 * is independent of the window and survives no-op redraws and scrolling. */
typedef struct {
  SDL_Texture *texture;
  unsigned used;
  int size, width, lines, bold;
  char text[RF_TEXT_SIZE];
} Ink;

typedef enum { HOME, LIST, DETAIL } Screen;

/* One screen's virtualized content: a total row count plus the small
 * cached DESC-ordered window that covers the visible cells. */
typedef struct {
  Screen screen;
  RFModule module;
  long count;
  int win_first, win_n;
  size_t pending_n;
  RFThread *threads;
  RFEntry *entries;
  RFSend *pending;
  double scroll;
  const char *title;
} View;

/* Snapshot of the outgoing screen, kept while the slide transition plays. */
typedef struct {
  View view;
  char title[RF_TITLE_SIZE];
} Ghost;

typedef struct {
  SDL_Window *window;
  SDL_Renderer *renderer;
  SDL_Texture *backdrop;
  RFStore store;
  const RFTheme *theme;
  Screen screen;
  RFModule module;
  unsigned frame;
  int dirty, next_frame, writing, scroll, background;
  int height, down, dragged, y_down, y_last;
  int pressed, hover;
  int pop_id, pop_age, fade;
  int sparkle;
  double scroll_float, velocity;
  int fling, bar;
  double drag_anchor, drag_total;
  unsigned last_move, tick_last;
  int bake_budget;
  SDL_FingerID finger;
  int finger_active;
  long count;
  int win_first, win_n;
  size_t pending_n;
  RFThread win_threads[WIN_ROWS];
  RFEntry win_entries[WIN_ROWS];
  RFSend win_pending[OUTBOX_MAX];
  char thread[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char draft[RF_TEXT_SIZE];
  char composition[SDL_TEXTEDITINGEVENT_TEXT_SIZE];
  const char *notice;
  Ghost ghost;
  int slide, dir;
  unsigned enter_t;
  Ink cache[CACHE];
} App;

static const char *module_name(RFModule module)
{
  return module == RF_MESS ? "MESS" : "FLOOR";
}

static void destroy_texture(SDL_Texture *texture)
{
  if (texture) SDL_DestroyTexture(texture);
}

static void label(App *app, const char *text, int x, int y, int width,
                  int size, int lines, int bold, SDL_Color color)
{
  if (!text[0]) return;
  Ink *hit = NULL;
  Ink *old = &app->cache[0];
  for (size_t i = 0; i < CACHE; ++i) {
    Ink *item = &app->cache[i];
    if (!item->texture || item->used < old->used) old = item;
    if (item->texture && item->width == width && item->size == size &&
        item->lines == lines && item->bold == bold && !strcmp(item->text, text)) {
      hit = item;
      break;
    }
  }
  if (!hit) {
    if (!app->bake_budget) {
      app->next_frame = 1;
      return;
    }
    --app->bake_budget;
    SDL_Texture *texture = rf_text_bake(app->renderer, text, size, width, lines, bold);
    if (!texture) return;
    destroy_texture(old->texture);
    old->texture = texture;
    old->size = size;
    old->width = width;
    old->lines = lines;
    old->bold = bold;
    (void)snprintf(old->text, sizeof old->text, "%s", text);
    hit = old;
  }
  hit->used = app->frame;
  (void)SDL_SetTextureColorMod(hit->texture, color.r, color.g, color.b);
  SDL_Rect where = { x, y, 0, 0 };
  if (SDL_QueryTexture(hit->texture, NULL, NULL, &where.w, &where.h) == 0)
    (void)SDL_RenderCopy(app->renderer, hit->texture, NULL, &where);
}

static void badge(App *app, SDL_Rect box, const char *text, RFState state)
{
  rf_plate(app->renderer, box, app->theme, state);
  label(app, text, box.x + 12, box.y + 8, box.w - 21, 13, 1, 1, app->theme->brass);
}

static int inside(SDL_Rect r, int x, int y)
{
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static int row_height(const App *app) { return app->screen == LIST ? 60 : 86; }
static int area_height(const App *app) { return app->height - HEAD - FOOT; }

static size_t total_rows(const App *app)
{
  return app->screen == DETAIL
    ? (size_t)(app->count + (long)app->pending_n) : (size_t)app->count;
}

static double scroll_max(const App *app)
{
  double total = (double)total_rows(app) * row_height(app);
  double max = total - area_height(app);
  return max > 0 ? max : 0;
}

/* Diminishing resistance past the ends, like pulling a rubber band. */
static double soft(double d) { return d * 120.0 / (120.0 + d) * 1.6; }

static double rubber(double pos, double max)
{
  if (pos > max) return max + soft(pos - max);
  if (pos < 0) return -soft(-pos);
  return pos;
}

static void set_scroll(App *app, double pos)
{
  app->scroll_float = pos;
  int clamped = rf_scroll_clamp((int)pos, area_height(app), row_height(app),
                                total_rows(app));
  if (clamped != app->scroll) {
    app->scroll = clamped;
    app->dirty = 1;
  }
}

static void scroll_to(App *app, double y)
{
  if (y > INT_MAX) y = INT_MAX;
  if (y < 0) y = 0;
  int clamped = rf_scroll_clamp((int)y, area_height(app), row_height(app),
                                total_rows(app));
  app->velocity = 0;
  app->fling = 0;
  set_scroll(app, (double)clamped);
}

/* Fling friction, edge bounce and underdamped spring-back. Runs after the
 * finger leaves, in real seconds. */
static void physics(App *app, double dt)
{
  if (!app->fling || app->down) return;
  double max = scroll_max(app);
  double pos = app->scroll_float;
  double v = app->velocity;
  if (pos < 0.0 || pos > max) {
    double target = pos < 0.0 ? 0.0 : max;
    double a = -SPRING_K * (pos - target) - SPRING_C * v;
    v += a * dt;
    pos += v * dt;
    if (fabs(pos - target) < 0.5 && fabs(v) < 8.0) {
      pos = target;
      v = 0;
      app->fling = 0;
    }
  } else {
    v -= v * FRICTION * dt;
    double next = pos + v * dt;
    if ((v > 0 && next > max) || (v < 0 && next < 0)) {
      pos = v > 0 ? max : 0;
      v = -v * BOUNCE_REST;
      if (fabs(v) < 40) {
        v = 0;
        app->fling = 0;
      }
    } else {
      pos = next;
    }
    if (fabs(v) < 6.0 && pos >= 0 && pos <= max) {
      v = 0;
      app->fling = 0;
    }
  }
  app->velocity = v;
  set_scroll(app, pos);
  app->dirty = 1;
}

/* Gentle smoothstep for the slide; a low-overshoot back curve for the
 * little settle when menu items build in. */
static double ease(double p) { return p * p * (3.0 - 2.0 * p); }

static double ease_drop(double p)
{
  const double c1 = 0.7, c3 = c1 + 1.0;
  double q = p - 1.0;
  return 1.0 + c3 * q * q * q + c1 * q * q;
}

static int row_drop(int t)
{
  if (t <= 0) return 10;
  if (t >= BOUNCE_FRAMES) return 0;
  return (int)((1.0 - ease_drop((double)t / BOUNCE_FRAMES)) * 10.0);
}

static SDL_Rect back_box(void) { return (SDL_Rect){ 12, 10, 72, 50 }; }
static SDL_Rect card_box(int i) { return (SDL_Rect){ 23, 211 + i * 122, 314, 101 }; }
static SDL_Rect finish_box(const App *app)
{ return (SDL_Rect){ 24, app->height - FOOT - 48, 158, 36 }; }
static SDL_Rect composer_box(const App *app)
{ return (SDL_Rect){ 15, app->height - FOOT + 25, 241, 35 }; }
static SDL_Rect queue_box(const App *app)
{ return (SDL_Rect){ 264, app->height - FOOT + 25, 83, 35 }; }

typedef enum {
  ELEM_NONE = 0, ELEM_BACK, ELEM_QUEUE, ELEM_COMPOSER,
  ELEM_FINISH, ELEM_MESS, ELEM_FLOOR, ELEM_ROWS = 64
} Elem;

static RFState state_for(const App *app, int id)
{
  if (app->pressed == id) return RF_STATE_PRESSED;
  if (app->hover == id) return RF_STATE_HOVER;
  return RF_STATE_NORMAL;
}

/* Interactive element under a point; mirrors the hit order of click(). */
static int hit(App *app, int x, int y)
{
  if (app->screen == HOME) {
    if (inside(finish_box(app), x, y)) return ELEM_FINISH;
    for (int i = 0; i < 2; ++i)
      if (inside(card_box(i), x, y)) return i ? ELEM_FLOOR : ELEM_MESS;
    return ELEM_NONE;
  }
  if (inside(back_box(), x, y)) return ELEM_BACK;
  if (app->screen == DETAIL) {
    if (inside(composer_box(app), x, y)) return ELEM_COMPOSER;
    if (inside(queue_box(app), x, y)) return ELEM_QUEUE;
    return ELEM_NONE;
  }
  if (app->count > 0 && y >= HEAD && y < app->height - FOOT && x >= 16 && x < 344) {
    size_t i = (size_t)(app->scroll + y - HEAD) / (size_t)row_height(app);
    if (i < (size_t)app->count) return ELEM_ROWS + (int)i;
  }
  return ELEM_NONE;
}

static int box_for(const App *app, int id, SDL_Rect *out)
{
  switch (id) {
    case ELEM_BACK: *out = back_box(); return 1;
    case ELEM_QUEUE: *out = queue_box(app); return 1;
    case ELEM_COMPOSER: *out = composer_box(app); return 1;
    case ELEM_FINISH: *out = finish_box(app); return 1;
    case ELEM_MESS: *out = card_box(0); return 1;
    case ELEM_FLOOR: *out = card_box(1); return 1;
    default: break;
  }
  if (id >= ELEM_ROWS && app->screen == LIST && app->count > 0) {
    int i = id - ELEM_ROWS;
    if (i >= 0 && (long)i < app->count) {
      *out = (SDL_Rect){ 16, HEAD + i * row_height(app) - app->scroll + 4,
                         328, row_height(app) - 9 };
      return 1;
    }
  }
  return 0;
}

static void home(App *app, int dx, int anim)
{
  label(app, "PLANT CONTROL", 23 + dx, 116, 280, 29, 1, 1, app->theme->ink);
  label(app, "Select a department", 24 + dx, 158, 250, 16, 1, 0, app->theme->dim);
  static const char *const sections[] = { "MESS", "FLOOR" };
  static const char *const descriptions[] = {
    "Conversations and dispatch", "Runs and agent transcripts"
  };
  for (int i = 0; i < 2; ++i) {
    int y = 211 + 122 * i + (anim >= 0 ? row_drop(anim - i * 2) : 0);
    SDL_Rect box = card_box(i);
    box.x += dx;
    box.y = y;
    rf_plate(app->renderer, box, app->theme,
             state_for(app, i ? ELEM_FLOOR : ELEM_MESS));
    rf_fill(app->renderer, (SDL_Rect){ 41 + dx, y + 80, 5, 5 }, app->theme->signal);
    label(app, sections[i], 41 + dx, y + 18, 200, 24, 1, 1, app->theme->brass);
    label(app, descriptions[i], 41 + dx, y + 54, 240, 15, 1, 0, app->theme->ink);
    label(app, ">", 292 + dx, y + 25, 27, 22, 1, 1, app->theme->brass);
  }
}

/* Rows for one view. `anim` counts frames since the view started entering
 * (staggered build-in); `exitp` is 0..1 while the view slides out (rows sink
 * away staggered). -1 disables each. */
static void rows_in(App *app, const View *v, int dx, int anim, double exitp)
{
  size_t total = v->screen == DETAIL
    ? (size_t)(v->count + (long)v->pending_n) : (size_t)v->count;
  if (!total) return;
  const RFTheme *theme = app->theme;
  int height = v->screen == LIST ? 60 : 86;
  SDL_Rect clip = { 0, HEAD, WIDTH, area_height(app) };
  (void)SDL_RenderSetClipRect(app->renderer, &clip);
  RFRange range = rf_visible((int)v->scroll, clip.h, height, total);
  for (size_t i = range.first; i < range.end; ++i) {
    int y = HEAD + (int)i * height - (int)v->scroll;
    if (anim >= 0) {
      y += row_drop(anim - (int)i * ROW_STAGGER);
    } else if (exitp >= 0.0) {
      double p = exitp * 1.5 - (double)i * 0.04;
      if (p > 0.0) {
        if (p > 1.0) p = 1.0;
        y += (int)(p * p * 8.0);
      }
    }
    if (v->screen == LIST) {
      long idx = (long)i - v->win_first;
      if (idx < 0 || idx >= v->win_n) continue;
      const RFThread *item = &v->threads[idx];
      rf_plate(app->renderer, (SDL_Rect){ 16 + dx, y + 4, 328, height - 9 },
               theme, state_for(app, ELEM_ROWS + (int)i));
      label(app, item->title, 33 + dx, y + 18, 265, 17, 1, 1, theme->ink);
      label(app, ">", 310 + dx, y + 18, 20, 15, 1, 1, theme->brass);
    } else if ((long)i < v->count) {
      long d = v->count - 1 - (long)i;
      long idx = d - v->win_first;
      if (idx < 0 || idx >= v->win_n) continue;
      const RFEntry *item = &v->entries[idx];
      rf_fill(app->renderer, (SDL_Rect){ 17 + dx, y + 5, 326, height - 10 }, theme->plate);
      rf_fill(app->renderer, (SDL_Rect){ 17 + dx, y + 5, 2, height - 10 }, theme->edge);
      label(app, item->author, 32 + dx, y + 10, 270, 13, 1, 1, theme->brass);
      label(app, item->text, 32 + dx, y + 31, 293, 15, 2, 0, theme->ink);
    } else {
      long q = (long)i - v->count;
      if (q < 0 || (size_t)q >= v->pending_n) continue;
      const RFSend *item = &v->pending[v->pending_n - (size_t)q - 1];
      rf_plate(app->renderer, (SDL_Rect){ 43 + dx, y + 5, 300, height - 10 },
               theme, RF_STATE_NORMAL);
      label(app, "YOU / LOCAL OUTBOX", 61 + dx, y + 11, 249, 13, 1, 1, theme->signal);
      label(app, item->text, 61 + dx, y + 34, 263, 15, 2, 0, theme->ink);
    }
  }
  (void)SDL_RenderSetClipRect(app->renderer, NULL);
}

/* Sparkle layer: pulsing status dot, release ripple and theme-switch veil.
 * Only runs when sparkle is on, so snapshot mode always converges. */
static void sparkle_frame(App *app)
{
  int phase = (int)(app->frame % 90);
  int k = phase < 45 ? phase : 90 - phase;
  SDL_Color pulse = app->theme->signal;
  pulse.a = (Uint8)(50 + k * 205 / 45);
  SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
  rf_fill(app->renderer, (SDL_Rect){ 339, app->height - FOOT + 8, 4, 4 }, pulse);
  SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
  app->next_frame = 1;
  if (app->pop_id != ELEM_NONE && app->pop_age < POP_FRAMES) {
    SDL_Rect box = { 0, 0, 0, 0 };
    if (box_for(app, app->pop_id, &box)) {
      int grow = app->pop_age + 1;
      SDL_Rect ring = { box.x - grow, box.y - grow,
                        box.w + grow * 2, box.h + grow * 2 };
      rf_ring(app->renderer, ring, app->theme->brass,
              (Uint8)(110 * (POP_FRAMES - app->pop_age) / POP_FRAMES));
    }
    ++app->pop_age;
    app->next_frame = 1;
  }
  if (app->fade > 0) {
    SDL_Color veil = app->theme->soot;
    veil.a = (Uint8)(255 * app->fade / FADE_FRAMES);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer, (SDL_Rect){ 0, 0, WIDTH, app->height }, veil);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
    --app->fade;
    app->next_frame = 1;
  }
}

/* One screen view at horizontal offset dx. `anim` frames since entering
 * (staggered build-in), `exitp` slide-out progress, `live` draws the
 * interactive chrome (back tint, finish badge, composer state). */
static void draw_screen(App *app, const View *v, int dx, int anim,
                        double exitp, int live)
{
  const RFTheme *theme = app->theme;
  rf_plate(app->renderer, (SDL_Rect){ 12 + dx, 10, 336, 50 }, theme, RF_STATE_NORMAL);
  label(app, v->screen == HOME ? "refAInery / FOUNDRY" : module_name(v->module),
        (v->screen == HOME ? 29 : 88) + dx, 22, 300, 22, 1, 1, theme->brass);
  if (v->screen == HOME) {
    home(app, dx, anim);
    if (live) badge(app, finish_box(app), "Switch finish", state_for(app, ELEM_FINISH));
    return;
  }
  if (live) {
    RFState back = state_for(app, ELEM_BACK);
    if (back != RF_STATE_NORMAL) {
      SDL_Color tint = back == RF_STATE_PRESSED ? theme->dark : theme->brass;
      tint.a = back == RF_STATE_PRESSED ? 150 : 46;
      SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
      rf_fill(app->renderer, (SDL_Rect){ 14 + dx, 12, 68, 46 }, tint);
      SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
    }
  }
  label(app, "< Back", 27 + dx, 26, 56, 13, 1, 1, theme->ink);
  if (v->screen == DETAIL) label(app, v->title ? v->title : "", 16 + dx, 77, 140, 14, 1, 1, theme->ink);
  rows_in(app, v, dx, anim, exitp);
  if (v->screen == DETAIL) {
    int y = app->height - FOOT;
    SDL_Rect box = composer_box(app);
    box.x += dx;
    rf_plate(app->renderer, box, theme, state_for(app, ELEM_COMPOSER));
    const char *prompt = v->module == RF_MESS ? "Write a message" : "Write a reply";
    if (live && app->composition[0]) prompt = app->composition;
    else if (live && app->draft[0]) prompt = app->draft;
    label(app, prompt, 27 + dx, y + 33, 214, 14, 1, 0, theme->ink);
    SDL_Rect queue = queue_box(app);
    queue.x += dx;
    badge(app, queue, "Queue", state_for(app, ELEM_QUEUE));
  }
}

static View live_view(App *app)
{
  View v;
  v.screen = app->screen;
  v.module = app->module;
  v.count = app->count;
  v.win_first = app->win_first;
  v.win_n = app->win_n;
  v.pending_n = app->pending_n;
  v.threads = app->win_threads;
  v.entries = app->win_entries;
  v.pending = app->win_pending;
  v.scroll = app->scroll_float;
  v.title = app->title;
  return v;
}

/* iOS-style scroll indicator: two fill rects, only while it is on screen.
 * Alpha decays to zero after scrolling stops so idle frames cost nothing. */
static void draw_bar(App *app)
{
  long total = total_rows(app);
  double max = scroll_max(app);
  if (!app->bar || app->screen == HOME || total <= 0 || max <= 0) return;
  int track = area_height(app) - 8;
  int len = (int)((double)area_height(app) /
                  ((double)total * row_height(app)) * track);
  if (len < BAR_MIN) len = BAR_MIN;
  if (len > track) len = track;
  double p = app->scroll_float;
  if (p < 0) p = 0;
  if (p > max) p = max;
  int y = HEAD + 4 + (int)(p / max * (track - len));
  int x = WIDTH - BAR_W - 3;
  SDL_Color tint = app->theme->ink;
  tint.a = (Uint8)app->bar;
  SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
  rf_fill(app->renderer, (SDL_Rect){ x + 1, y, 1, len }, tint);
  rf_fill(app->renderer, (SDL_Rect){ x, y + 1, BAR_W, len - 2 }, tint);
  SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
}

static void draw(App *app)
{
  const RFTheme *theme = app->theme;
  ++app->frame;
  app->bake_budget = 8;
  app->next_frame = 0;
  rf_fill(app->renderer, (SDL_Rect){ 0, 0, WIDTH, app->height }, theme->soot);
  if (app->backdrop) (void)SDL_RenderCopy(app->renderer, app->backdrop, NULL, NULL);
  if (app->slide > 0) {
    /* Push/pop: both screens move with a gentle ease. */
    double p = 1.0 - (double)app->slide / SLIDE_FRAMES;
    int off = (int)(ease(p) * WIDTH);
    draw_screen(app, &app->ghost.view, -app->dir * off, -1, p, 0);
    View live = live_view(app);
    draw_screen(app, &live, app->dir * (WIDTH - off), (int)app->enter_t, -1.0, 1);
    app->next_frame = 1;
  } else {
    View live = live_view(app);
    draw_screen(app, &live, 0, (int)app->enter_t, -1.0, 1);
  }
  draw_bar(app);
  int y = app->height - FOOT;
  rf_fill(app->renderer, (SDL_Rect){ 0, y, WIDTH, FOOT }, theme->dark);
  const char *status = app->notice ? app->notice :
    "PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
  label(app, status, 17, y + 5, 320, 11, 1, 1, theme->signal);
  if (app->sparkle) sparkle_frame(app);
  if (app->slide > 0 || app->enter_t < ENTER_MAX) app->next_frame = 1;
  app->dirty = app->next_frame;
}

static int compose_ready(const App *app)
{
  return app->screen == DETAIL &&
    app->draft[strspn(app->draft, " \t\r\n")] != '\0' && !app->composition[0];
}

/* Fetch the cached window covering the visible cells, only when the current
 * window no longer does. SQLite counts are immediate, so nothing else to wait
 * for. */
static void refill(App *app)
{
  if (app->screen == HOME) return;
  int height = row_height(app);
  RFRange v = rf_visible(app->scroll, area_height(app), height, total_rows(app));
  long first, span;
  if (app->screen == LIST) {
    first = (long)v.first;
    span = (long)(v.end - v.first);
  } else {
    first = app->count - (long)v.end;
    span = (long)(v.end - v.first);
  }
  if (first < 0) first = 0;
  if (app->win_n > 0 && app->win_first <= first &&
      app->win_first + app->win_n >= first + span) return;
  int want = (int)first - WIN_OVER;
  if (want < 0) want = 0;
  int need = (int)span + 2 * WIN_OVER;
  if (need > WIN_ROWS) need = WIN_ROWS;
  size_t got = 0;
  int rc = app->screen == LIST ?
    rf_store_threads_at(&app->store, app->module, want,
                        app->win_threads, (size_t)need, &got) :
    rf_store_entries_at(&app->store, app->module, app->thread, want,
                        app->win_entries, (size_t)need, &got);
  if (rc == SQLITE_OK) {
    app->win_first = want;
    app->win_n = (int)got;
    app->dirty = 1;
  } else {
    app->notice = "Local database error";
  }
}

static void open_list(App *app)
{
  long count = 0;
  if (rf_store_thread_count(&app->store, app->module, &count) == SQLITE_OK)
    app->count = count;
  else {
    app->count = 0;
    app->notice = "Local database error";
  }
  app->win_first = -1;
  app->win_n = 0;
  refill(app);
  SDL_SetWindowTitle(app->window, module_name(app->module));
  app->dirty = 1;
}

static void open_detail(App *app)
{
  long count = 0;
  if (rf_store_entry_count(&app->store, app->module, app->thread, &count) == SQLITE_OK)
    app->count = count;
  else {
    app->count = 0;
    app->notice = "Local database error";
  }
  size_t n = 0;
  if (rf_store_outbox(&app->store, app->module, app->thread,
                      app->win_pending, OUTBOX_MAX, &n) != SQLITE_OK) n = 0;
  app->pending_n = n;
  app->win_first = -1;
  app->win_n = 0;
  scroll_to(app, INT_MAX);
  refill(app);
  SDL_SetWindowTitle(app->window, app->title);
  app->dirty = 1;
}

static void ghost_clear(Ghost *g)
{
  free(g->view.threads);
  free(g->view.entries);
  free(g->view.pending);
  memset(g, 0, sizeof *g);
}

/* Push or pop a screen, keeping the outgoing view for the slide transition. */
static void go(App *app, Screen next, int dir)
{
  Ghost *g = &app->ghost;
  ghost_clear(g);
  g->view.screen = app->screen;
  g->view.module = app->module;
  g->view.count = app->count;
  g->view.win_first = app->win_first;
  g->view.win_n = app->win_n;
  g->view.pending_n = app->pending_n;
  g->view.scroll = app->scroll_float;
  (void)snprintf(g->title, sizeof g->title, "%s", app->title);
  g->view.title = g->title;
  int n = app->win_n > WIN_ROWS ? WIN_ROWS : app->win_n;
  if (n > 0) {
    g->view.threads = malloc(sizeof *app->win_threads * (size_t)n);
    g->view.entries = malloc(sizeof *app->win_entries * (size_t)n);
    g->view.pending = malloc(sizeof *app->win_pending * OUTBOX_MAX);
    if (g->view.threads && g->view.entries && g->view.pending) {
      memcpy(g->view.threads, app->win_threads, sizeof *app->win_threads * (size_t)n);
      memcpy(g->view.entries, app->win_entries, sizeof *app->win_entries * (size_t)n);
      memcpy(g->view.pending, app->win_pending, sizeof *app->win_pending * OUTBOX_MAX);
    } else {
      ghost_clear(g);
    }
  }
  app->count = 0;
  app->pending_n = 0;
  app->win_first = -1;
  app->win_n = 0;
  app->scroll = 0;
  app->scroll_float = 0;
  app->velocity = 0;
  app->fling = 0;
  app->bar = 0;
  app->notice = NULL;
  app->writing = 0;
  app->draft[0] = '\0';
  app->composition[0] = '\0';
  app->screen = next;
  app->dir = dir;
  app->slide = SLIDE_FRAMES;
  app->enter_t = 0;
  app->dirty = 1;
}

static void click(App *app, int x, int y)
{
  if (app->screen == HOME) {
    if (inside(finish_box(app), x, y)) {
      app->theme = app->theme == &rf_foundry ? &rf_blueprint : &rf_foundry;
      destroy_texture(app->backdrop);
      app->backdrop = rf_backdrop(app->renderer, WIDTH, app->height, app->theme);
      if (app->sparkle) app->fade = FADE_FRAMES;
      app->dirty = 1;
      return;
    }
    for (int i = 0; i < 2; ++i) {
      if (!inside(card_box(i), x, y)) continue;
      app->module = i ? RF_FLOOR : RF_MESS;
      go(app, LIST, 1);
      open_list(app);
      return;
    }
    return;
  }
  if (inside(back_box(), x, y)) {
    Screen last = app->screen;
    if (last == DETAIL) SDL_StopTextInput();
    go(app, last == LIST ? HOME : LIST, -1);
    if (app->screen == LIST) open_list(app);
    else SDL_SetWindowTitle(app->window, "refAInery / Foundry");
    return;
  }
  if (app->screen == DETAIL) {
    if (inside(composer_box(app), x, y)) {
      SDL_Window *window = SDL_GetKeyboardFocus();
      if (window) {
        int w = 0;
        int h = 0;
        SDL_GetWindowSize(window, &w, &h);
        SDL_Rect ime = { 0, h - h * 43 / app->height, w, h * 35 / app->height };
        SDL_SetTextInputRect(&ime);
      }
      SDL_StartTextInput();
      app->writing = 1;
    } else if (inside(queue_box(app), x, y) && compose_ready(app)) {
      SDL_StopTextInput();
      app->writing = 0;
      RFSend send = { .module = app->module, .created = (int64_t)time(NULL) };
      unsigned int nonce[4];
      sqlite3_randomness((int)sizeof nonce, nonce);
      (void)snprintf(send.operation, sizeof send.operation,
                     "preview-%08x%08x%08x%08x", nonce[0], nonce[1], nonce[2], nonce[3]);
      (void)snprintf(send.thread, sizeof send.thread, "%s", app->thread);
      (void)snprintf(send.text, sizeof send.text, "%s", app->draft);
      if (rf_store_send(&app->store, &send) == SQLITE_OK) {
        size_t n = 0;
        (void)rf_store_outbox(&app->store, app->module, app->thread,
                              app->win_pending, OUTBOX_MAX, &n);
        app->pending_n = n;
        app->draft[0] = '\0';
        app->composition[0] = '\0';
      } else {
        app->notice = "Could not queue locally";
      }
      app->dirty = 1;
    }
    return;
  }
  if (app->count > 0 && y >= HEAD && y < app->height - FOOT && x >= 16 && x < 344) {
    size_t i = (size_t)(app->scroll + y - HEAD) / (size_t)row_height(app);
    if ((long)i >= app->count) return;
    long idx = (long)i - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFThread *row = &app->win_threads[idx];
    (void)snprintf(app->thread, sizeof app->thread, "%s", row->id);
    (void)snprintf(app->title, sizeof app->title, "%s", row->title);
    go(app, DETAIL, 1);
    open_detail(app);
  }
}

static void pointer(App *app, int event, int x, int y, int mouse)
{
  if (event == 0) {
    app->down = 1;
    app->dragged = 0;
    app->y_down = y;
    app->y_last = y;
    app->velocity = 0;
    app->fling = 0;
    app->drag_anchor = app->scroll_float;
    app->drag_total = 0;
    app->last_move = SDL_GetTicks();
    int id = hit(app, x, y);
    if (id != app->pressed) {
      app->pressed = id;
      app->dirty = 1;
    }
  } else if (event == 1) {
    if (app->down && app->screen != HOME &&
        app->y_down >= HEAD && app->y_down < app->height - FOOT) {
      if (!app->dragged && abs(y - app->y_down) > 5) {
        app->dragged = 1;
        if (app->pressed != ELEM_NONE) {
          app->pressed = ELEM_NONE;
          app->dirty = 1;
        }
      }
      if (app->dragged) {
        int delta = app->y_last - y;
        app->drag_total += delta;
        set_scroll(app, rubber(app->drag_anchor + app->drag_total,
                               scroll_max(app)));
        unsigned now = SDL_GetTicks();
        unsigned dt = now - app->last_move;
        if (dt > 0) {
          double inst = (double)delta * 1000.0 / dt;
          app->velocity += (inst - app->velocity) * 0.35;
        }
        app->last_move = now;
        app->dirty = 1;
      }
      app->y_last = y;
    } else if (!app->down && mouse) {
      int id = hit(app, x, y);
      if (id != app->hover) {
        app->hover = id;
        app->dirty = 1;
      }
    }
  } else if (event == 2 && app->down) {
    app->down = 0;
    int id = hit(app, x, y);
    if (!app->dragged) {
      if (app->sparkle && id != ELEM_NONE && id == app->pressed) {
        app->pop_id = id;
        app->pop_age = 0;
      }
      app->pressed = ELEM_NONE;
      app->hover = mouse ? id : ELEM_NONE;
      app->dirty = 1;
      click(app, x, y);
    } else {
      /* Release: hand the position to the physics loop as a fling, or let
       * the spring pull an overscrolled list back to its ends. */
      double max = scroll_max(app);
      app->fling = app->scroll_float < 0.0 || app->scroll_float > max ||
        fabs(app->velocity) >= FLING_MIN;
      if (!app->fling) app->velocity = 0;
      if (app->pressed != ELEM_NONE) {
        app->pressed = ELEM_NONE;
        app->dirty = 1;
      }
    }
  }
}

static void layout(App *app, SDL_Window *window)
{
  int w = 0;
  int h = 0;
  SDL_GetWindowSize(window, &w, &h);
  app->height = w > 0 && h > 0 ? (int)((double)h / w * WIDTH) : HEIGHT;
  if (app->height < 560) app->height = 560;
  if (app->height > 900) app->height = 900;
  (void)SDL_RenderSetLogicalSize(app->renderer, WIDTH, app->height);
  destroy_texture(app->backdrop);
  app->backdrop = rf_backdrop(app->renderer, WIDTH, app->height, app->theme);
  scroll_to(app, app->scroll_float);
  app->dirty = 1;
}

static int input(App *app, SDL_Window *window, const SDL_Event *event)
{
  switch (event->type) {
    case SDL_APP_TERMINATING:
    case SDL_QUIT: return 0;
    case SDL_APP_WILLENTERBACKGROUND: app->background = 1; break;
    case SDL_APP_DIDENTERFOREGROUND: app->background = 0; app->dirty = 1; break;
    case SDL_WINDOWEVENT:
      if (event->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) layout(app, window);
      if (event->window.event == SDL_WINDOWEVENT_EXPOSED) app->dirty = 1;
      break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
      if (event->button.which != SDL_TOUCH_MOUSEID && event->button.button == SDL_BUTTON_LEFT)
        pointer(app, event->type == SDL_MOUSEBUTTONDOWN ? 0 : 2,
                event->button.x, event->button.y, 1);
      break;
    case SDL_MOUSEMOTION:
      if (event->motion.which != SDL_TOUCH_MOUSEID)
        pointer(app, 1, event->motion.x, event->motion.y, 1);
      break;
    case SDL_FINGERDOWN:
      if (!app->finger_active) {
        app->finger = event->tfinger.fingerId;
        app->finger_active = 1;
        pointer(app, 0, (int)(event->tfinger.x * WIDTH),
                (int)(event->tfinger.y * app->height), 0);
      }
      break;
    case SDL_FINGERMOTION:
    case SDL_FINGERUP:
      if (app->finger_active && event->tfinger.fingerId == app->finger) {
        pointer(app, event->type == SDL_FINGERUP ? 2 : 1,
                (int)(event->tfinger.x * WIDTH), (int)(event->tfinger.y * app->height), 0);
        if (event->type == SDL_FINGERUP) app->finger_active = 0;
      }
      break;
    case SDL_MOUSEWHEEL:
      if (app->screen != HOME)
        scroll_to(app, app->scroll_float - (double)event->wheel.y * 48);
      break;
    case SDL_TEXTINPUT:
      if (app->writing && app->screen == DETAIL) {
        size_t length = strlen(app->draft);
        size_t extra = strlen(event->text.text);
        if (length + extra <= TEXT_LIMIT) {
          memcpy(app->draft + length, event->text.text, extra + 1);
          app->composition[0] = '\0';
          app->dirty = 1;
        }
      }
      break;
    case SDL_TEXTEDITING:
      if (app->writing) {
        (void)snprintf(app->composition, sizeof app->composition, "%s", event->edit.text);
        app->dirty = 1;
      }
      break;
    case SDL_KEYDOWN:
      if (event->key.keysym.sym == SDLK_ESCAPE && app->screen != HOME) click(app, 30, 27);
      else if (app->screen == HOME && event->key.keysym.sym == SDLK_1) click(app, 40, 235);
      else if (app->screen == HOME && event->key.keysym.sym == SDLK_2) click(app, 40, 356);
      else if (event->key.keysym.sym == SDLK_RETURN && app->screen == LIST)
        click(app, 40, HEAD + 12);
      else if (event->key.keysym.sym == SDLK_RETURN && compose_ready(app)) {
        /* Queue via the same path as the button. */
        SDL_Rect queue = queue_box(app);
        click(app, queue.x + queue.w / 2, queue.y + queue.h / 2);
      }
      else if (event->key.keysym.sym == SDLK_BACKSPACE && app->writing) {
        size_t n = strlen(app->draft);
        if (n && !app->composition[0]) {
          while (--n > 0 && ((unsigned char)app->draft[n] & 0xc0) == 0x80) {}
          app->draft[n] = '\0';
          app->dirty = 1;
        }
      }
      break;
    default: break;
  }
  return 1;
}

/* Returns -1 on close, 0 if no frame changed, or 1 if a frame was drawn. */
static int advance(App *app, int snapshot_chat)
{
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (!input(app, app->window, &event)) return -1;
  }
  if (app->slide > 0) {
    if (--app->slide == 0) ghost_clear(&app->ghost);
    ++app->enter_t;
    app->dirty = 1;
  } else if (app->enter_t < ENTER_MAX) {
    ++app->enter_t;
    app->dirty = 1;
  }
  if (snapshot_chat && app->screen == LIST && app->count > 0)
    click(app, 40, HEAD + 20);
  unsigned now = SDL_GetTicks();
  double dt = (now - app->tick_last) / 1000.0;
  app->tick_last = now;
  if (dt > 0.033) dt = 0.033;
  if (dt < 0) dt = 0;
  physics(app, dt);
  if (app->screen != HOME && (app->down || app->fling)) {
    app->bar = BAR_MAX;
  } else if (app->bar > 0) {
    app->bar -= BAR_MAX / BAR_FADE;
    if (app->bar < 0) app->bar = 0;
  }
  if (app->bar) app->dirty = 1;
  if (app->screen != HOME) refill(app);
  if (!app->dirty || app->background) return 0;
  draw(app);
  return 1;
}

#if defined(__EMSCRIPTEN__)
static void browser_frame(void *data)
{
  App *app = data;
  int drew = advance(app, 0);
  if (drew > 0) SDL_RenderPresent(app->renderer);
  /* No pthread join on the browser main thread. The page owns this process. */
  if (drew < 0) emscripten_cancel_main_loop();
}
#endif

static int save_frame(App *app, const char *path)
{
  int width = 0;
  int height = 0;
  if (SDL_GetRendererOutputSize(app->renderer, &width, &height) < 0) return -1;
  SDL_Surface *surface = SDL_CreateRGBSurface(0, width, height, 32,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  if (!surface) return -1;
  int result = SDL_RenderReadPixels(app->renderer, NULL, SDL_PIXELFORMAT_ARGB8888,
                                    surface->pixels, surface->pitch);
  if (!result) result = SDL_SaveBMP(surface, path);
  SDL_FreeSurface(surface);
  return result;
}

static int seed(RFStore *store)
{
  char cursor[RF_CURSOR_SIZE];
  int rc = rf_store_cursor_get(store, RF_MESS, cursor);
  if (rc != SQLITE_OK || !strcmp(cursor, "preview-v1")) return rc;
  if (cursor[0]) return SQLITE_MISMATCH;
  rc = rf_store_begin(store);
  if (rc != SQLITE_OK) return rc;
  static const char *const titles[] = {
    "Boiler Room", "Night Shift", "Dispatch", "Machine Room", "Workshop · 工房"
  };
  static const char *const chat[] = {
    "Pressure is steady. I’ll keep an eye on the east valve.",
    "Copy that. Meet me at the platform when the bell rings.",
    "作業完了。次のシフトに引き継ぎます。 🔧",
    "The spare gauge turned up in the tool cupboard.",
    "Mark the older readings for review, but leave them in the log."
  };
  static const char *const floor[] = {
    "Inspecting the work queue and loading the saved context.",
    "Two checks passed. Writing the report before the next step.",
    "The tool returned a warning. Nothing has been deployed.",
    "Collected the run logs and verified the fixture.",
    "Waiting for the coordinator to dispatch the next task."
  };
  for (int module = RF_MESS; rc == SQLITE_OK && module <= RF_FLOOR; ++module) {
    for (int i = 0; rc == SQLITE_OK && i < 120; ++i) {
      char thread[24];
      char title[RF_TITLE_SIZE];
      (void)snprintf(thread, sizeof thread, "preview-%03d", i);
      if (i < 5 && module == RF_MESS)
        (void)snprintf(title, sizeof title, "%s", titles[i]);
      else
        (void)snprintf(title, sizeof title, "%s %03d",
                       module == RF_MESS ? "Dispatch line" : "Foundry run", i + 1);
      rc = rf_store_thread(store, (RFModule)module, thread, 2000 - i, title);
      int total = i == 0 ? 12000 : 12;
      for (int j = 0; rc == SQLITE_OK && j < total; ++j) {
        char event[24];
        (void)snprintf(event, sizeof event, "log-%05d", j);
        const char *author = module == RF_MESS ? (j % 2 ? "Ada" : "Sparks") :
          (j % 2 ? "Coordinator" : "Worker");
        rc = rf_store_entry(store, (RFModule)module, thread, event, j, author,
                            (module == RF_MESS ? chat : floor)[j % 5]);
      }
    }
  }
  if (rc == SQLITE_OK) rc = rf_store_cursor_set(store, RF_MESS, "preview-v1");
  if (rc == SQLITE_OK) rc = rf_store_commit(store);
  if (rc != SQLITE_OK) (void)rf_store_rollback(store);
  return rc;
}

int main(int argc, char **argv)
{
  const char *path = ":memory:";
  const char *snapshot = NULL;
  int snapshot_chat = 0;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--preview-db") && i + 1 < argc) path = argv[++i];
    else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snapshot = argv[++i];
    else if (!strcmp(argv[i], "--snapshot-chat") && i + 1 < argc) {
      snapshot_chat = 1;
      snapshot = argv[++i];
    } else {
      fprintf(stderr, "usage: %s [--preview-db PATH] [--snapshot PATH | --snapshot-chat PATH]\n", argv[0]);
      return 2;
    }
  }
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) {
    SDL_Log("SDL init: %s", SDL_GetError());
    return 1;
  }
  (void)SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
  Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#if defined(__IPHONEOS__)
  (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait");
  flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  SDL_Window *window = SDL_CreateWindow("refAInery / Foundry", SDL_WINDOWPOS_CENTERED,
    SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, flags);
  App *app = calloc(1, sizeof *app);
  char *pref = NULL;
  int status = 1;
#if defined(__IPHONEOS__)
  char local_path[2048];
  if (!strcmp(path, ":memory:")) {
    pref = SDL_GetPrefPath("refAInery", "FoundryPreview");
    if (!pref) goto cleanup;
    int length = snprintf(local_path, sizeof local_path, "%sfixture.sqlite", pref);
    if (length < 0 || (size_t)length >= sizeof local_path) goto cleanup;
    path = local_path;
  }
#endif
  if (!window || !app) goto cleanup;
  app->window = window;
  app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!app->renderer) app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  if (rf_store_open(&app->store, path) != SQLITE_OK) goto cleanup;
  (void)seed(&app->store);
  app->theme = &rf_foundry;
  /* Snapshot runs must converge on a still frame, so no ambient animation. */
  app->sparkle = !snapshot && !snapshot_chat;
  layout(app, window);
  SDL_StopTextInput();
  if (snapshot_chat) click(app, 40, 235);
#if defined(__EMSCRIPTEN__)
  if (!snapshot) emscripten_set_main_loop_arg(browser_frame, app, 0, 1);
#endif
  Uint32 deadline = SDL_GetTicks() + 6000;
  SDL_RendererInfo info = { 0 };
  (void)SDL_GetRendererInfo(app->renderer, &info);
  status = 0;
  for (;;) {
    int drew = advance(app, snapshot_chat);
    if (drew < 0) break;
    if (drew) {
      draw(app);
      if (snapshot && !app->next_frame &&
          (!snapshot_chat || (app->count > 0 && app->screen == DETAIL))) {
        status = save_frame(app, snapshot) < 0;
        break;
      }
      SDL_RenderPresent(app->renderer);
    }
    if (snapshot && SDL_TICKS_PASSED(SDL_GetTicks(), deadline)) {
      status = 1;
      break;
    }
    if (!drew || !(info.flags & SDL_RENDERER_PRESENTVSYNC)) SDL_Delay(12);
  }
cleanup:
  if (status) SDL_Log("preview: %s", SDL_GetError());
  if (app) {
    ghost_clear(&app->ghost);
    rf_store_close(&app->store);
    destroy_texture(app->backdrop);
    for (size_t i = 0; i < CACHE; ++i) destroy_texture(app->cache[i].texture);
    if (app->renderer) SDL_DestroyRenderer(app->renderer);
    free(app);
  }
  if (window) SDL_DestroyWindow(window);
  SDL_free(pref);
  SDL_Quit();
  return status;
}