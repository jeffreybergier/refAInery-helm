#include "text.h"
#include "theme.h"
#include "viewport.h"
#include "worker.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#define POP_FRAMES 12
#define SLIDE_FRAMES 16
#define BOUNCE_FRAMES 12
#define ROW_STAGGER 2
#define ENTER_MAX 48

/* Fixed-size window over SQLite rows. Texture cache is independent of the
 * window and survives no-op redraws, incremental scrolling and theme edits. */
typedef struct {
  SDL_Texture *texture;
  unsigned used;
  int size, width, lines, bold;
  char text[RF_TEXT_SIZE];
} Ink;

typedef enum { HOME, LIST, DETAIL } Screen;
typedef struct {
  SDL_Window *window;
  SDL_Renderer *renderer;
  SDL_Texture *backdrop;
  RFWorker *worker;
  RFPage *page, *newer;
  const RFTheme *theme;
  Screen screen;
  RFModule module;
  Screen from;
  RFModule from_module;
  RFPage *from_page, *from_newer;
  int from_scroll;
  char from_title[RF_TITLE_SIZE];
  int slide, dir;
  unsigned enter_t;
  unsigned serial, frame;
  int waiting, dirty, next_frame, writing, scroll, older, background;
  int height, down, dragged, y_down, y_last;
  int pressed, hover;
  int pop_id, pop_age, fade;
  int sparkle;
  double scroll_float, velocity;
  int bake_budget;
  SDL_FingerID finger;
  int finger_active;
  char thread[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char draft[RF_TEXT_SIZE];
  char composition[SDL_TEXTEDITINGEVENT_TEXT_SIZE];
  const char *notice;
  Ink cache[CACHE];
} App;

static const char *module_name(RFModule module)
{
  return module == RF_MESS ? "MESS" : "FLOOR";
}

/* Penner ease-out-back: overshoots slightly, then settles — the little
 * bounce menu items build in with. */
static double ease_out_back(double p)
{
  const double c1 = 1.70158, c3 = c1 + 1.0;
  double q = p - 1.0;
  return 1.0 + c3 * q * q * q + c1 * q * q;
}

/* Vertical build-in offset for a row or card that started t frames ago. */
static int row_drop(int t)
{
  if (t <= 0) return 18;
  if (t >= BOUNCE_FRAMES) return 0;
  return (int)((1.0 - ease_out_back((double)t / BOUNCE_FRAMES)) * 18.0);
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

static size_t page_rows(const RFPage *page)
{
  return page ? page->count + page->pending_count : 0;
}

static size_t row_count(const App *app)
{
  return page_rows(app->page) + page_rows(app->newer);
}

static int can_page(const App *app)
{
  if (!app->page || app->page->count != RF_WINDOW_PAGE || app->waiting) return 0;
  /* A third page replaces the newest window. Don't discard visible rows. */
  return !app->newer || app->scroll + area_height(app) <=
    (int)page_rows(app->page) * row_height(app);
}

static void scroll_to(App *app, double y)
{
  if (y > INT_MAX) y = INT_MAX;
  if (y < 0) y = 0;
  int clamped = rf_scroll_clamp((int)y, area_height(app), row_height(app), row_count(app));
  app->scroll_float = clamped == (int)y ? y : clamped;
  if (clamped != app->scroll) {
    app->scroll = clamped;
    app->dirty = 1;
  }
}

/* Push or pop a screen, keeping the outgoing view for the slide transition. */
static void go(App *app, Screen next, int dir)
{
  free(app->from_page);
  free(app->from_newer);
  app->from = app->screen;
  app->from_module = app->module;
  app->from_page = app->page;
  app->from_newer = app->newer;
  app->from_scroll = app->scroll;
  (void)snprintf(app->from_title, sizeof app->from_title, "%s", app->title);
  app->page = NULL;
  app->newer = NULL;
  app->scroll = 0;
  app->scroll_float = 0;
  app->velocity = 0;
  app->older = 0;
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

static void load(App *app, RFAction action, const RFKey *before)
{
  if (app->waiting) return;
  RFRequest request = { .serial = ++app->serial, .action = action,
                         .module = app->module, .older = before != NULL };
  if (before) request.before = *before;
  (void)snprintf(request.thread, sizeof request.thread, "%s", app->thread);
  if (action == RF_COMPOSE)
    (void)snprintf(request.text, sizeof request.text, "%s", app->draft);
  if (rf_worker_submit(app->worker, &request)) {
    app->waiting = 1;
    app->older = request.older;
    app->notice = NULL;
  } else {
    app->notice = "Could not load local data";
  }
  app->dirty = 1;
}

static void accept(App *app)
{
  RFPage *page = rf_worker_take(app->worker);
  if (!page) return;
  app->waiting = 0;
  if (page->serial != app->serial || page->result != SQLITE_OK) {
    app->notice = "Local database error";
    free(page);
  } else if (app->older && page->count == 0) {
    app->notice = "No older rows";
    free(page);
  } else if (app->older && app->screen == DETAIL && app->newer && !can_page(app)) {
    app->notice = "Scroll toward the oldest entries";
    free(page);
  } else if (app->older && app->screen == DETAIL && app->page) {
    int keep = rf_scroll_prepend(app->scroll, row_height(app), page->count);
    free(app->newer);
    app->newer = app->page;
    app->page = page;
    app->velocity = 0;
    scroll_to(app, keep);
    app->notice = "Older entries loaded above";
  } else {
    free(app->page);
    free(app->newer);
    app->page = page;
    app->newer = NULL;
    SDL_SetWindowTitle(app->window, app->screen == DETAIL ? app->title : module_name(app->module));
    if (page->action == RF_COMPOSE) {
      app->draft[0] = '\0';
      app->composition[0] = '\0';
    }
    app->velocity = 0;
    scroll_to(app, app->screen == DETAIL ? INT_MAX : 0);
  }
  app->dirty = 1;
}

static SDL_Rect more_box(void) { return (SDL_Rect){ 256, 69, 92, 33 }; }
static SDL_Rect latest_box(void) { return (SDL_Rect){ 163, 69, 86, 33 }; }
static SDL_Rect back_box(void) { return (SDL_Rect){ 12, 10, 72, 50 }; }
static SDL_Rect card_box(int i) { return (SDL_Rect){ 23, 211 + i * 122, 314, 101 }; }
static SDL_Rect finish_box(const App *app)
{ return (SDL_Rect){ 24, app->height - FOOT - 48, 158, 36 }; }
static SDL_Rect composer_box(const App *app)
{ return (SDL_Rect){ 15, app->height - FOOT + 25, 241, 35 }; }
static SDL_Rect queue_box(const App *app)
{ return (SDL_Rect){ 264, app->height - FOOT + 25, 83, 35 }; }

typedef enum {
  ELEM_NONE = 0, ELEM_BACK, ELEM_MORE, ELEM_LATEST, ELEM_QUEUE,
  ELEM_COMPOSER, ELEM_FINISH, ELEM_MESS, ELEM_FLOOR, ELEM_ROWS = 64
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
  if (app->older && !app->waiting && inside(latest_box(), x, y)) return ELEM_LATEST;
  if (app->page && can_page(app) && inside(more_box(), x, y)) return ELEM_MORE;
  if (app->screen == DETAIL) {
    if (inside(composer_box(app), x, y)) return ELEM_COMPOSER;
    if (inside(queue_box(app), x, y)) return ELEM_QUEUE;
    return ELEM_NONE;
  }
  if (app->page && y >= HEAD && y < app->height - FOOT && x >= 16 && x < 344) {
    size_t i = (size_t)(app->scroll + y - HEAD) / (size_t)row_height(app);
    if (i < app->page->count) return ELEM_ROWS + (int)i;
  }
  return ELEM_NONE;
}

static int box_for(const App *app, int id, SDL_Rect *out)
{
  switch (id) {
    case ELEM_BACK: *out = back_box(); return 1;
    case ELEM_MORE: *out = more_box(); return 1;
    case ELEM_LATEST: *out = latest_box(); return 1;
    case ELEM_QUEUE: *out = queue_box(app); return 1;
    case ELEM_COMPOSER: *out = composer_box(app); return 1;
    case ELEM_FINISH: *out = finish_box(app); return 1;
    case ELEM_MESS: *out = card_box(0); return 1;
    case ELEM_FLOOR: *out = card_box(1); return 1;
    default: break;
  }
  if (id >= ELEM_ROWS && app->screen == LIST && app->page) {
    int i = id - ELEM_ROWS;
    if (i >= 0 && (size_t)i < app->page->count) {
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
    int y = 211 + 122 * i + (anim >= 0 ? row_drop(anim - i * 3) : 0);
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

/* Rows for one screen view. `anim` counts frames since the view started
 * entering (staggered bounce build-in); `exitp` is 0..1 while the view is
 * sliding out (rows sink away staggered). -1 disables each. */
static void rows_in(App *app, Screen screen, RFPage *page, RFPage *newer,
                    int scroll, int dx, int anim, double exitp)
{
  if (!page) return;
  const RFTheme *theme = app->theme;
  int height = screen == LIST ? 60 : 86;
  size_t count = page_rows(page) + page_rows(newer);
  SDL_Rect clip = { 0, HEAD, WIDTH, area_height(app) };
  (void)SDL_RenderSetClipRect(app->renderer, &clip);
  RFRange range = rf_visible(scroll, clip.h, height, count);
  for (size_t i = range.first; i < range.end; ++i) {
    int y = HEAD + (int)i * height - scroll;
    if (anim >= 0) {
      y += row_drop(anim - (int)i * ROW_STAGGER);
    } else if (exitp >= 0.0) {
      double p = exitp * 1.5 - (double)i * 0.05;
      if (p > 0.0) {
        if (p > 1.0) p = 1.0;
        y += (int)(p * p * 14.0);
      }
    }
    if (screen == LIST) {
      const RFThread *item = &page->rows.threads[i];
      rf_plate(app->renderer, (SDL_Rect){ 16 + dx, y + 4, 328, height - 9 },
               theme, state_for(app, ELEM_ROWS + (int)i));
      label(app, item->title, 33 + dx, y + 18, 265, 17, 1, 1, theme->ink);
      label(app, ">", 310 + dx, y + 18, 20, 15, 1, 1, theme->brass);
    } else {
      const RFPage *src = page;
      size_t p = i;
      if (p >= page_rows(src)) {
        p -= page_rows(src);
        src = newer;
      }
      if (!src || p >= page_rows(src)) continue;
      if (p < src->count) {
        const RFEntry *item = &src->rows.entries[src->count - p - 1];
        rf_fill(app->renderer, (SDL_Rect){ 17 + dx, y + 5, 326, height - 10 }, theme->plate);
        rf_fill(app->renderer, (SDL_Rect){ 17 + dx, y + 5, 2, height - 10 }, theme->edge);
        label(app, item->author, 32 + dx, y + 10, 270, 13, 1, 1, theme->brass);
        label(app, item->text, 32 + dx, y + 31, 293, 15, 2, 0, theme->ink);
      } else {
        p -= src->count;
        const RFSend *item = &src->pending[src->pending_count - p - 1];
        rf_plate(app->renderer, (SDL_Rect){ 43 + dx, y + 5, 300, height - 10 },
                 theme, RF_STATE_NORMAL);
        label(app, "YOU / LOCAL OUTBOX", 61 + dx, y + 11, 249, 13, 1, 1, theme->signal);
        label(app, item->text, 61 + dx, y + 34, 263, 15, 2, 0, theme->ink);
      }
    }
  }
  (void)SDL_RenderSetClipRect(app->renderer, NULL);
}

/* Sparkle layer: pulsing status dot, release ripple and transition veil.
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
              (Uint8)(170 * (POP_FRAMES - app->pop_age) / POP_FRAMES));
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
 * interactive chrome (badges, back tint). */
static void draw_screen(App *app, Screen screen, RFModule module, RFPage *page,
                        RFPage *newer, int scroll, const char *title, int dx,
                        int anim, double exitp, int live)
{
  const RFTheme *theme = app->theme;
  rf_plate(app->renderer, (SDL_Rect){ 12 + dx, 10, 336, 50 }, theme, RF_STATE_NORMAL);
  label(app, screen == HOME ? "refAInery / FOUNDRY" : module_name(module),
        (screen == HOME ? 29 : 88) + dx, 22, 300, 22, 1, 1, theme->brass);
  if (screen == HOME) {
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
  if (screen == DETAIL) label(app, title, 16 + dx, 77, 140, 14, 1, 1, theme->ink);
  if (live) {
    if (app->older && !app->waiting) badge(app, latest_box(), "Latest", state_for(app, ELEM_LATEST));
    if (can_page(app)) badge(app, more_box(), screen == LIST ? "Next page" : "Older", state_for(app, ELEM_MORE));
  }
  rows_in(app, screen, page, newer, scroll, dx, anim, exitp);
  if (screen == DETAIL) {
    int y = app->height - FOOT;
    SDL_Rect box = composer_box(app);
    box.x += dx;
    rf_plate(app->renderer, box, theme, state_for(app, ELEM_COMPOSER));
    const char *prompt = module == RF_MESS ? "Write a message" : "Write a reply";
    if (live && app->composition[0]) prompt = app->composition;
    else if (live && app->draft[0]) prompt = app->draft;
    label(app, prompt, 27 + dx, y + 33, 214, 14, 1, 0, theme->ink);
    SDL_Rect queue = queue_box(app);
    queue.x += dx;
    badge(app, queue, "Queue", state_for(app, ELEM_QUEUE));
  }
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
    /* Push/pop: both screens move, with a slight overshoot settle. */
    double p = 1.0 - (double)app->slide / SLIDE_FRAMES;
    int off = (int)(ease_out_back(p) * WIDTH);
    draw_screen(app, app->from, app->from_module, app->from_page, app->from_newer,
                app->from_scroll, app->from_title, -app->dir * off, -1, p, 0);
    draw_screen(app, app->screen, app->module, app->page, app->newer,
                app->scroll, app->title, app->dir * (WIDTH - off),
                (int)app->enter_t, -1.0, 1);
    app->next_frame = 1;
  } else {
    draw_screen(app, app->screen, app->module, app->page, app->newer,
                app->scroll, app->title, 0, (int)app->enter_t, -1.0, 1);
  }
  int y = app->height - FOOT;
  rf_fill(app->renderer, (SDL_Rect){ 0, y, WIDTH, FOOT }, theme->dark);
  const char *status = app->notice ? app->notice : app->waiting ? "Reading local database…" :
    "PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
  label(app, status, 17, y + 5, 320, 11, 1, 1, theme->signal);
  if (app->sparkle) sparkle_frame(app);
  if (app->slide > 0 || app->enter_t < ENTER_MAX) app->next_frame = 1;
  app->dirty = app->next_frame;
}

static int compose_ready(const App *app)
{
  return app->screen == DETAIL && app->page && !app->waiting &&
    app->draft[strspn(app->draft, " \t\r\n")] != '\0' && !app->composition[0];
}

static void click(App *app, int x, int y)
{
  if (app->waiting) return;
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
      load(app, RF_LOAD_LIST, NULL);
      return;
    }
    return;
  }
  if (inside(back_box(), x, y)) {
    Screen last = app->screen;
    if (last == DETAIL) SDL_StopTextInput();
    go(app, last == LIST ? HOME : LIST, -1);
    if (app->screen == LIST) load(app, RF_LOAD_LIST, NULL);
    else SDL_SetWindowTitle(app->window, "refAInery / Foundry");
    return;
  }
  RFAction action = app->screen == LIST ? RF_LOAD_LIST : RF_LOAD_DETAIL;
  if (app->older && inside(latest_box(), x, y)) {
    load(app, action, NULL);
    return;
  }
  if (app->page && can_page(app) && inside(more_box(), x, y)) {
    const RFKey *key = app->screen == LIST ?
      &app->page->rows.threads[RF_WINDOW_PAGE - 1].key :
      &app->page->rows.entries[RF_WINDOW_PAGE - 1].key;
    load(app, action, key);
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
      load(app, RF_COMPOSE, NULL);
    }
    return;
  }
  if (app->page && y >= HEAD && y < app->height - FOOT && x >= 16 && x < 344) {
    size_t i = (size_t)(app->scroll + y - HEAD) / (size_t)row_height(app);
    if (i >= app->page->count) return;
    const RFThread *row = &app->page->rows.threads[i];
    (void)snprintf(app->thread, sizeof app->thread, "%s", row->id);
    (void)snprintf(app->title, sizeof app->title, "%s", row->title);
    go(app, DETAIL, 1);
    load(app, RF_LOAD_DETAIL, NULL);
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
        scroll_to(app, app->scroll_float + delta);
        app->velocity = 0.6 * app->velocity + 0.4 * delta;
        if (app->velocity > 52) app->velocity = 52;
        if (app->velocity < -52) app->velocity = -52;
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
    } else if (app->pressed != ELEM_NONE) {
      app->pressed = ELEM_NONE;
      app->dirty = 1;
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
  scroll_to(app, app->scroll);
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
      if (app->writing && app->screen == DETAIL && !app->waiting) {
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
      if (app->writing && !app->waiting) {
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
      else if (event->key.keysym.sym == SDLK_RETURN && compose_ready(app)) load(app, RF_COMPOSE, NULL);
      else if (event->key.keysym.sym == SDLK_BACKSPACE && app->writing && !app->waiting) {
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
  accept(app);
  if (app->slide > 0) {
    if (--app->slide == 0) {
      free(app->from_page);
      free(app->from_newer);
      app->from_page = NULL;
      app->from_newer = NULL;
    }
    ++app->enter_t;
    app->dirty = 1;
  } else if (app->enter_t < ENTER_MAX) {
    ++app->enter_t;
    app->dirty = 1;
  }
  if (snapshot_chat && app->screen == LIST && app->page) click(app, 40, HEAD + 20);
  if (!app->down && (app->velocity > 0.25 || app->velocity < -0.25)) {
    scroll_to(app, app->scroll_float + app->velocity);
    app->velocity *= 0.89;
  }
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
  app->worker = rf_worker_start(path);
  if (!app->renderer || !app->worker) goto cleanup;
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
      if (snapshot && !app->next_frame && (!snapshot_chat || (app->page && app->screen == DETAIL))) {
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
    rf_worker_stop(app->worker);
    free(app->page);
    free(app->newer);
    free(app->from_page);
    free(app->from_newer);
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
