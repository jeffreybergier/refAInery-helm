#include "listview.h"
#include "text.h"
#include "theme.h"
#include "viewport.h"
#include "store.h"

#ifdef RF_NATIVE_NOC
#include "noc_worker.h"
#include "noc_outbox.h"
#endif

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
EM_JS(int, web_enabled, (void), { return Module.nocEnabled ? 1 : 0; });
EM_JS(void, web_start, (void), { Module.startNoc(); });
EM_JS(void, web_select, (const char *key), { Module.selectNoc(UTF8ToString(key)); });
EM_JS(void, web_older, (const char *key), { Module.olderNoc(UTF8ToString(key)); });
EM_JS(void, web_position, (const char *key, double position), {
  Module.rememberNoc(UTF8ToString(key), position);
});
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
#define ENTER_MAX 32
#define WIN_ROWS 96
#define WIN_OVER 24
#define OUTBOX_MAX 8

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
  size_t pending_n;
  const RFListView *lv;
  const char *title;
} View;

/* Snapshot of the outgoing screen, kept while the slide transition plays. */
typedef struct {
  View view;
  RFListView lv;
  char title[RF_TITLE_SIZE];
} Ghost;

typedef struct {
  SDL_Window *window;
  SDL_Renderer *renderer;
  SDL_Texture *backdrop;
  RFStore store;
#ifdef RF_NATIVE_NOC
  RFNocWorker *noc;
  unsigned noc_revision;
#endif
#if defined(__EMSCRIPTEN__)
  int web_state, web_detail, web_older, web_tx, web_ok;
  double web_restore;
#endif
  int networked, fixture_write, can_queue;
  const RFTheme *theme;
  Screen screen;
  RFModule module;
  unsigned frame;
  int dirty, next_frame, writing, background;
  int height, down, dragged, y_down, y_last;
  int pressed, hover;
  int pop_id, pop_age, fade;
  int sparkle;
  RFListView lv;
  unsigned tick_last;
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

/* Gentle smoothstep for the slide. */
static double ease(double p) { return p * p * (3.0 - 2.0 * p); }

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

/* Row context handed to the generic list model: one per view (live or the
 * frozen ghost), so the same model serves both screens during a slide. */
typedef struct {
  App *app;
  Screen screen;
  RFModule module;
  long count;
  size_t pending_n;
  int frozen;
} RowCtx;

static long row_count(void *ctx)
{
  const RowCtx *rc = ctx;
  return rc->screen == DETAIL ? rc->count + (long)rc->pending_n : rc->count;
}

static int row_h(void *ctx)
{
  return ((const RowCtx *)ctx)->screen == LIST ? 60 : 86;
}

/* Fetch the cached window covering the visible cells, only when the current
 * window no longer does. SQLite counts are immediate, so nothing else to
 * wait for. */
static void ensure_rows(void *ctx, int first, int last)
{
  RowCtx *rc = ctx;
  App *app = rc->app;
  if (rc->frozen || rc->screen == HOME) return;
  long d_first = rc->screen == LIST ? (long)first
                                    : rc->count - (long)last;
  if (d_first < 0) d_first = 0;
  if (app->win_n > 0 && app->win_first <= d_first &&
      app->win_first + app->win_n >= d_first + (last - first))
    return;
  int want = (int)d_first - WIN_OVER;
  if (want < 0) want = 0;
  int need = last - first + 2 * WIN_OVER;
  if (need > WIN_ROWS) need = WIN_ROWS;
  size_t got = 0;
  int rc2 = rc->screen == LIST ?
    rf_store_threads_at(&app->store, rc->module, want,
                        app->win_threads, (size_t)need, &got) :
    rf_store_entries_at(&app->store, rc->module, app->thread, want,
                        app->win_entries, (size_t)need, &got);
  if (rc2 == SQLITE_OK) {
    app->win_first = want;
    app->win_n = (int)got;
    app->dirty = 1;
  } else {
    app->notice = "Local database error";
  }
}

static RFState row_state(void *ctx, int row)
{
  return state_for(((RowCtx *)ctx)->app, ELEM_ROWS + row);
}

static void draw_row(void *ctx, SDL_Renderer *renderer, const RFTheme *theme,
                     int row, int y, int width, int dx)
{
  (void)width;
  RowCtx *rc = ctx;
  App *app = rc->app;
  int height = rc->screen == LIST ? 60 : 86;
  if (rc->screen == LIST) {
    long idx = (long)row - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFThread *item = &app->win_threads[idx];
    rf_plate(renderer, (SDL_Rect){ 16 + dx, y + 4, 328, height - 9 },
             theme, row_state(ctx, row));
    label(app, item->title, 33 + dx, y + 18, 265, 17, 1, 1, theme->ink);
    label(app, ">", 310 + dx, y + 18, 20, 15, 1, 1, theme->brass);
  } else if ((long)row < rc->count) {
    long d = rc->count - 1 - (long)row;
    long idx = d - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFEntry *item = &app->win_entries[idx];
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, 326, height - 10 }, theme->plate);
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, 2, height - 10 }, theme->edge);
    label(app, item->author, 32 + dx, y + 10, 270, 13, 1, 1, theme->brass);
    label(app, item->text, 32 + dx, y + 31, 293, 15, 2, 0, theme->ink);
  } else {
    long q = (long)row - rc->count;
    if (q < 0 || (size_t)q >= rc->pending_n) return;
    const RFSend *item = &app->win_pending[rc->pending_n - (size_t)q - 1];
    rf_plate(renderer, (SDL_Rect){ 43 + dx, y + 5, 300, height - 10 },
             theme, RF_STATE_NORMAL);
    const char *state = "YOU / LOCAL OUTBOX";
    if (app->networked) {
      static const char *const states[] = { "QUEUED", "SENDING", "OUTCOME UNKNOWN", "ACCEPTED", "REJECTED" };
      if ((unsigned)item->status < sizeof states / sizeof states[0]) state = states[item->status];
    }
    label(app, state, 61 + dx, y + 11, 249, 13, 1, 1, theme->signal);
    label(app, item->text, 61 + dx, y + 34, 263, 15, 2, 0, theme->ink);
  }
}

static RFListModel make_model(RowCtx *ctx)
{
  RFListModel model;
  model.ctx = ctx;
  model.count = row_count;
  model.row_height = row_h;
  model.ensure = ensure_rows;
  model.state_of = row_state;
  model.draw_row = draw_row;
  return model;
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
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->lv, &model, HEAD, y,
                           area_height(app));
    if (i >= 0) return ELEM_ROWS + i;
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
      int s = rf_scroll_clamp((int)app->lv.pos, area_height(app),
                              row_height(app), total_rows(app));
      *out = (SDL_Rect){ 16, HEAD + i * row_height(app) - s + 4,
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
    int y = 211 + 122 * i + (anim >= 0 ? rf_list_drop(anim - i * 2) : 0);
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
  {
    RowCtx rc = { app, v->screen, v->module, v->count, v->pending_n, !live };
    RFListModel model = make_model(&rc);
    rf_list_draw(v->lv, &model, app->renderer, theme, HEAD,
                 WIDTH, area_height(app), dx, anim, exitp);
  }
  if (v->screen == DETAIL && (!app->networked || (live && app->can_queue))) {
    int y = app->height - FOOT;
    SDL_Rect box = composer_box(app);
    box.x += dx;
    rf_plate(app->renderer, box, theme, state_for(app, ELEM_COMPOSER));
    const char *prompt = v->module == RF_MESS ? "Write a message" :
      app->networked && !app->thread[0] ? "Write a goal" : "Write a reply";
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
  v.pending_n = app->pending_n;
  v.lv = &app->lv;
  v.title = app->title;
  return v;
}

static void draw(App *app)
{
  const RFTheme *theme = app->theme;
  ++app->frame;
  app->bake_budget = 8;
  app->next_frame = 0;
  rf_fill(app->renderer, (SDL_Rect){ 0, 0, WIDTH, app->height }, theme->soot);
  if (app->backdrop) (void)SDL_RenderCopy(app->renderer, app->backdrop, NULL, NULL);
  int y = app->height - FOOT;
  rf_fill(app->renderer, (SDL_Rect){ 0, y, WIDTH, FOOT }, theme->dark);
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
  if (app->screen != HOME) {
    RowCtx rc = { app, app->screen, app->module, app->count,
                  app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    rf_list_bar(&app->lv, &model, app->renderer, theme, HEAD,
                WIDTH, area_height(app));
  }
  const char *status = app->notice ? app->notice : app->networked ?
    "NOC  /  LOCAL CACHE" : "PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
#if defined(__EMSCRIPTEN__)
  if (!app->notice && app->networked) {
    static const char *const modes[] = { "NOC / CONNECTING", "FLOOR / CACHED OR RECONNECTING",
      "FLOOR / CURRENT", "NOC / UNAVAILABLE", "NOC / SIGN-IN REQUIRED" };
    status = modes[app->web_state];
    if (app->web_state == 2 && app->screen == DETAIL && !app->web_detail)
      status = "TRANSCRIPT / NOT CURRENT";
    if (app->web_older && app->screen == DETAIL)
      badge(app, (SDL_Rect){ 17, y + 25, 149, 34 }, "Load older", RF_STATE_NORMAL);
  }
#endif
  label(app, status, 17, y + 5, 320, 11, 1, 1, theme->signal);
  if (app->fixture_write && app->screen == LIST && app->module == RF_FLOOR)
    badge(app, (SDL_Rect){ 17, y + 25, 125, 34 }, "New goal", RF_STATE_NORMAL);
  if (app->sparkle) sparkle_frame(app);
  if (app->slide > 0 || app->enter_t < ENTER_MAX) app->next_frame = 1;
  app->dirty = app->next_frame;
}

static int compose_ready(const App *app)
{
  return app->screen == DETAIL && (!app->networked || app->can_queue) &&
    app->draft[strspn(app->draft, " \t\r\n")] != '\0' && !app->composition[0];
}

static void open_list(App *app)
{
  long count = 0;
#ifdef RF_NATIVE_NOC
  rf_noc_worker_select(app->noc, app->module, "");
#endif
#if defined(__EMSCRIPTEN__)
  if (app->networked) web_select("");
#endif
  if (rf_store_thread_count(&app->store, app->module, &count) == SQLITE_OK)
    app->count = count;
  else {
    app->count = 0;
    app->notice = "Local database error";
  }
  app->win_first = -1;
  app->win_n = 0;
  SDL_SetWindowTitle(app->window, module_name(app->module));
  app->dirty = 1;
}

static void refresh_detail(App *app)
{
#ifdef RF_NATIVE_NOC
  app->can_queue = app->fixture_write && rf_noc_can_queue(&app->store, app->module, app->thread);
#endif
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
  app->dirty = 1;
}

static void open_detail(App *app)
{
#ifdef RF_NATIVE_NOC
  rf_noc_worker_select(app->noc, app->module, app->thread);
#endif
#if defined(__EMSCRIPTEN__)
  if (app->networked) {
    app->web_detail = app->web_older = 0;
    app->web_restore = -1;
    web_select(app->thread);
  }
#endif
  refresh_detail(app);
  RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->lv, &model, area_height(app), INT_MAX);
  SDL_SetWindowTitle(app->window, app->title);
}

static void ghost_clear(Ghost *g)
{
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
  g->view.pending_n = app->pending_n;
  (void)snprintf(g->title, sizeof g->title, "%s", app->title);
  g->view.title = g->title;
  g->view.lv = &g->lv;
  g->lv = app->lv;
  g->lv.velocity = 0;
  g->lv.fling = 0;
  g->lv.bar = 0;
  app->count = 0;
  app->pending_n = 0;
  app->win_first = -1;
  app->win_n = 0;
  rf_list_reset(&app->lv);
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
#if defined(__EMSCRIPTEN__)
      if (app->networked && !i) {
        app->notice = "MESS / NOT CONNECTED IN THIS BUILD";
        app->dirty = 1;
        return;
      }
#endif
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
#if defined(__EMSCRIPTEN__)
    if (app->web_older && inside((SDL_Rect){ 17, app->height - FOOT + 25, 149, 34 }, x, y)) {
      web_older(app->thread);
      return;
    }
#endif
    if ((!app->networked || app->can_queue) && inside(composer_box(app), x, y)) {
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
      int queued;
#ifdef RF_NATIVE_NOC
      if (app->networked) queued = rf_noc_queue(&app->store, app->module, app->thread, app->draft);
      else
#endif
        queued = rf_store_send(&app->store, &send) == SQLITE_OK;
      if (queued) {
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
  if (app->fixture_write && app->module == RF_FLOOR &&
      inside((SDL_Rect){ 17, app->height - FOOT + 25, 125, 34 }, x, y)) {
    app->thread[0] = '\0';
    snprintf(app->title, sizeof app->title, "New FLOOR goal");
    go(app, DETAIL, 1);
    open_detail(app);
    return;
  }
  if (app->count > 0 && y >= HEAD && y < app->height - FOOT && x >= 16 && x < 344) {
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->lv, &model, HEAD, y,
                           area_height(app));
    if (i < 0) return;
    long idx = (long)i - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFThread *row = &app->win_threads[idx];
    (void)snprintf(app->thread, sizeof app->thread, "%s", row->id);
    (void)snprintf(app->title, sizeof app->title, "%s", row->title);
    go(app, DETAIL, 1);
    open_detail(app);
  }
}

#if defined(__EMSCRIPTEN__)
/* The browser worker parses and commits the persistent projection. These
 * callbacks materialize its published rows in SDL's in-memory SQLite view. */
static App *web_app;

static int web_sql(const char *sql, const char *key)
{
  sqlite3_stmt *stmt = NULL;
  int ok = sqlite3_prepare_v2(web_app->store.db, sql, -1, &stmt, NULL) == SQLITE_OK &&
    (!key || sqlite3_bind_text(stmt, 1, key, -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
    sqlite3_step(stmt) == SQLITE_DONE;
  sqlite3_finalize(stmt);
  return ok;
}

EMSCRIPTEN_KEEPALIVE void rf_web_state(int state)
{
  App *app = web_app;
  if (!app || state < 0 || state > 4) return;
  app->web_state = state;
  app->notice = NULL;
  if (state != 2) app->web_detail = 0;
  if (state == 4) {
    (void)web_sql("DELETE FROM entries WHERE module=2", NULL);
    (void)web_sql("DELETE FROM threads WHERE module=2", NULL);
    go(app, HOME, -1);
    ghost_clear(&app->ghost);
    app->slide = 0;
  }
  app->dirty = 1;
}

EMSCRIPTEN_KEEPALIVE int rf_web_begin(int detail, const char *key, int replace)
{
  App *app = web_app;
  if (!app || app->web_tx || (detail && (app->screen != DETAIL || strcmp(app->thread, key)))) return 0;
  if (rf_store_begin(&app->store) != SQLITE_OK) return 0;
  app->web_tx = app->web_ok = 1;
  if (detail && replace) app->web_ok = web_sql("DELETE FROM entries WHERE module=2 AND thread=?1", key);
  else if (!detail && replace) app->web_ok = web_sql("DELETE FROM threads WHERE module=2", NULL);
  return 1;
}

EMSCRIPTEN_KEEPALIVE void rf_web_thread(const char *key, double time, const char *title)
{
  App *app = web_app;
  if (app->web_tx && app->web_ok)
    app->web_ok = rf_store_thread(&app->store, RF_FLOOR, key, (int64_t)time, title) == SQLITE_OK;
}

EMSCRIPTEN_KEEPALIVE void rf_web_remove(const char *key)
{
  App *app = web_app;
  if (app->web_tx && app->web_ok)
    app->web_ok = web_sql("DELETE FROM threads WHERE module=2 AND id=?1", key) &&
      web_sql("DELETE FROM entries WHERE module=2 AND thread=?1", key);
}

EMSCRIPTEN_KEEPALIVE void rf_web_entry(const char *key, const char *id, double line,
                                     const char *name, const char *text)
{
  App *app = web_app;
  if (app->web_tx && app->web_ok)
    app->web_ok = rf_store_entry(&app->store, RF_FLOOR, key, id, (int64_t)line, name, text) == SQLITE_OK;
}

EMSCRIPTEN_KEEPALIVE int rf_web_end(int detail, int older, int prepended)
{
  App *app = web_app;
  if (!app->web_tx) return 0;
  app->web_tx = 0;
  if (!app->web_ok || rf_store_commit(&app->store) != SQLITE_OK) {
    (void)rf_store_rollback(&app->store);
    app->notice = "Could not update the local projection";
    app->dirty = 1;
    return 0;
  }
  if (app->screen == LIST) {
    if (rf_store_thread_count(&app->store, app->module, &app->count) != SQLITE_OK) app->count = 0;
  } else if (detail && app->screen == DETAIL) {
    app->web_older = older;
    const long prior_count = app->count;
    refresh_detail(app);
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    const double pos = app->web_restore >= 0 ? app->web_restore : prior_count == 0 ? INT_MAX :
      app->lv.pos + prepended * (double)row_h(&rc);
    app->web_restore = -1;
    rf_list_scroll_to(&app->lv, &model, area_height(app), pos);
  }
  app->win_first = -1;
  app->win_n = 0;
  app->dirty = 1;
  return 1;
}

EMSCRIPTEN_KEEPALIVE void rf_web_title(const char *key, const char *title)
{
  App *app = web_app;
  if (app->screen == DETAIL && !strcmp(key, app->thread) && strcmp(title, app->title)) {
    snprintf(app->title, sizeof app->title, "%s", title);
    SDL_SetWindowTitle(app->window, app->title);
    app->dirty = 1;
  }
}

EMSCRIPTEN_KEEPALIVE void rf_web_detail_state(const char *key, int current)
{
  App *app = web_app;
  if (app->screen == DETAIL && !strcmp(key, app->thread)) {
    app->web_detail = current;
    app->dirty = 1;
  }
}

EMSCRIPTEN_KEEPALIVE void rf_web_restore(const char *key, const char *title, double pos)
{
  App *app = web_app;
  if (app->screen != HOME) return;
  app->module = RF_FLOOR;
  snprintf(app->thread, sizeof app->thread, "%s", key);
  snprintf(app->title, sizeof app->title, "%s", title);
  go(app, DETAIL, 1);
  open_detail(app);
  app->web_restore = pos;
}
#endif

static void pointer(App *app, int event, int x, int y, int mouse)
{
  if (event == 0) {
    app->down = 1;
    app->dragged = 0;
    app->y_down = y;
    app->y_last = y;
    rf_list_press(&app->lv, app->lv.pos, SDL_GetTicks());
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
        RowCtx rc = { app, app->screen, app->module, app->count,
                      app->pending_n, 0 };
        RFListModel model = make_model(&rc);
        rf_list_move(&app->lv, app->y_last - y, &model,
                     area_height(app), SDL_GetTicks());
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
      RowCtx rc = { app, app->screen, app->module, app->count,
                    app->pending_n, 0 };
      RFListModel model = make_model(&rc);
      rf_list_release(&app->lv, &model, area_height(app));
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
  {
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    rf_list_scroll_to(&app->lv, &model, area_height(app),
                      app->lv.pos);
  }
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
      if (app->screen != HOME) {
        RowCtx rc = { app, app->screen, app->module, app->count,
                      app->pending_n, 0 };
        RFListModel model = make_model(&rc);
        rf_list_scroll_to(&app->lv, &model, area_height(app),
                          app->lv.pos - (double)event->wheel.y * 48);
      }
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
#if defined(__EMSCRIPTEN__)
      if (app->networked && app->screen != HOME) {
        const SDL_Keycode key = event->key.keysym.sym;
        if (key == SDLK_l && app->screen == DETAIL && app->web_older) {
          web_older(app->thread);
          break;
        }
        if (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN || key == SDLK_HOME || key == SDLK_END) {
          RowCtx rows = { app, app->screen, app->module, app->count, app->pending_n, 0 };
          RFListModel model = make_model(&rows);
          const int height = area_height(app);
          const double pos = key == SDLK_HOME ? 0 : key == SDLK_END ? INT_MAX :
            app->lv.pos + (key == SDLK_PAGEUP ? -height : height);
          rf_list_scroll_to(&app->lv, &model, height, pos);
          app->dirty = 1;
          break;
        }
      }
#endif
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
#ifdef RF_NATIVE_NOC
  unsigned revision = rf_noc_worker_revision(app->noc);
  if (revision != app->noc_revision) {
    app->noc_revision = revision;
    if (app->screen == LIST) open_list(app);
    if (app->screen == DETAIL) {
      RowCtx previous = { app, app->screen, app->module, app->count, app->pending_n, 0 };
      RFListModel old = make_model(&previous);
      int at_bottom = app->lv.pos >= rf_list_max(&app->lv, &old, area_height(app)) - 2;
      refresh_detail(app);
      if (at_bottom && !app->down) {
        RowCtx next = { app, app->screen, app->module, app->count, app->pending_n, 0 };
        RFListModel model = make_model(&next);
        rf_list_scroll_to(&app->lv, &model, area_height(app), INT_MAX);
      }
    }
  }
#endif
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
  RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
  RFListModel model = make_model(&rc);
  if (rf_list_physics(&app->lv, &model, area_height(app), dt))
    app->dirty = 1;
  if (app->screen != HOME &&
      rf_list_bar_tick(&app->lv, app->down || app->lv.fling))
    app->dirty = 1;
  if (!app->dirty || app->background) return 0;
  draw(app);
  return 1;
}

#if defined(__EMSCRIPTEN__)
static void browser_frame(void *data)
{
  App *app = data;
  int drew = advance(app, 0);
  if (drew > 0) {
    SDL_RenderPresent(app->renderer);
    if (app->networked && app->screen == DETAIL && app->count && app->web_restore < 0)
      web_position(app->thread, app->lv.pos);
  }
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
#if defined(__EMSCRIPTEN__)
  /* Do not let SDL intercept keyboard navigation in the HTML workspace. */
  (void)SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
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
#ifdef RF_NATIVE_NOC
    if (!app) goto cleanup;
    int mode = rf_noc_worker_config(&app->noc, pref, local_path, sizeof local_path);
    if (mode < 0) { SDL_SetError("Invalid native NOC profile"); goto cleanup; }
    app->networked = mode;
#endif
    if (!app || !app->networked) {
      int length = snprintf(local_path, sizeof local_path, "%sfixture.sqlite", pref);
      if (length < 0 || (size_t)length >= sizeof local_path) goto cleanup;
    }
    path = local_path;
  }
#endif
  if (!window || !app) goto cleanup;
  app->window = window;
  app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!app->renderer) app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  if (rf_store_open(&app->store, path) != SQLITE_OK) goto cleanup;
#ifdef RF_NATIVE_NOC
  if (app->noc) {
    if (!rf_noc_outbox_init(&app->store)) goto cleanup;
    app->fixture_write = rf_noc_worker_writable(app->noc);
    if (!rf_noc_worker_start(app->noc)) app->notice = "NOC worker unavailable";
  }
#endif
#if defined(__EMSCRIPTEN__)
  app->networked = web_enabled();
  web_app = app;
#endif
  if (!app->networked) (void)seed(&app->store);
  app->theme = &rf_foundry;
  /* Snapshot runs must converge on a still frame, so no ambient animation. */
  app->sparkle = !snapshot && !snapshot_chat;
  layout(app, window);
  SDL_StopTextInput();
  if (snapshot_chat) click(app, 40, 235);
#if defined(__EMSCRIPTEN__)
  if (!snapshot) {
    if (app->networked) web_start();
    emscripten_set_main_loop_arg(browser_frame, app, 0, 1);
  }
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
#ifdef RF_NATIVE_NOC
    rf_noc_worker_close(app->noc);
#endif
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