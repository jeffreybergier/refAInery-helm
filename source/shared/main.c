#include <stdarg.h>
#include <stdio.h>
#ifdef __APPLE__
#include <errno.h>
#include <mach-o/dyld.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif
#include "bench.h"
#include "listview.h"
#include "parts.h"
#include "screen_rows.h"
#include "session_model.h"
#include "text.h"
#include "theme.h"
#include "viewport.h"
#include "store.h"

#ifdef RF_NOC_CLIENT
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
#endif

#define WIDTH 360
#define HEIGHT 640
#define HEAD 110
#define FOOT 68
#define CACHE 256
#ifndef RF_TEXT_BYTES
#define RF_TEXT_BYTES (4u * 1024 * 1024)
#endif
#ifndef RF_TEXTURE_BYTES
#define RF_TEXTURE_BYTES (8u * 1024 * 1024)
#endif
#define MIN_PANE 360
#define MAX_PANE 440
#define MEDIA_CACHE 24
/* Bounded LINE pack preview cache; covers the picker's visible rows on
 * every realistic screen height and stays fixed regardless of catalog size. */
#define PICKER_MEDIA_CACHE 24
#define MEDIA_KEY_SIZE (RF_ID_SIZE + 528)
#define TEXT_LIMIT 3000
#define FADE_FRAMES 7
#define POP_FRAMES 10
#define SLIDE_FRAMES 10
#define ENTER_MAX 32
#define CANCEL_CONFIRM_MS 5000
#define FRAME_WAIT_MS 16
#define WIN_ROWS RF_PAGE_MAX
#define WIN_OVER 24
#define OUTBOX_MAX RF_PENDING_ROWS
#define CTRL_H 34
#define SRCH_H 30

/* Fixed-size window over SQLite rows. The row count comes from COUNT(*) and
 * only the visible cells are fetched, UITableView-style; the texture cache
 * is independent of the window and survives no-op redraws and scrolling. */
typedef struct {
  SDL_Texture *texture;
  unsigned used;
  size_t bytes;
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
  const char *title, *thread;
  int top, height;
  RFRowSource rows;
} View;

/* Snapshot of the outgoing screen, kept while the slide transition plays. */
typedef struct {
  View view;
  RFListView lv;
  char title[RF_TITLE_SIZE], thread[RF_ID_SIZE];
  RFFrozenRows rows;
} Ghost;

typedef struct {
  Screen screen;
  RFModule module;
  int can_queue, writing;
  int down, dragged, y_down, y_last;
  int pressed, hover, pop_id, pop_age;
  Uint32 pop_started, tick_last;
  RFListView lv;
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
  /* Flat-encoded compose artwork selection (see parts.h), built by the LINE
   * pack picker; empty for a plain send. Validated and cleared on queue. */
  char artwork[RF_ART_SIZE];
  /* LINE pack picker overlay over the MESS composer. picker_view: 0 closed,
   * 1 = the room's pack catalog, 2 = the assets of picker_pack. Rows are read
   * from committed SQLite only (bounded windows); the NOC worker fetches and
   * stages the catalog off-thread. emoji_tokens maps each [LINE emoji N]
   * placeholder inserted into the draft to its pack/asset; the placeholders
   * are resolved into text + artwork offsets at queue time, mirroring the NOC
   * web composer. A selected sticker takes precedence (it is sent alone). */
  int picker_view;
  char picker_pack[RF_PACK_ID_SIZE];
  char picker_kind[RF_SMALL_SIZE];
  RFPack picker_packs[RF_PAGE_MAX];
  size_t picker_packs_n;
  long picker_pack_total;
  RFPackAsset picker_assets[RF_PAGE_MAX];
  size_t picker_assets_n;
  long picker_asset_total;
  struct {
    char pack[RF_PACK_ID_SIZE];
    char asset[RF_ASSET_ID_SIZE];
  } emoji_tokens[RF_ARTWORK_MAX];
  size_t emoji_n;
  RFSessionQuery q;
  RFSessionModel smodel;
  int search_on;
  char search[RF_SMALL_SIZE];
  int steer, cancel_armed, session_detail, session_managed, can_cancel, can_wrap;
  Uint32 cancel_until;
  /* MESS list provider filter; "" shows every provider. Persisted in the
   * store prefs table so the choice survives restarts. */
  char service[RF_SMALL_SIZE];
  char request_id[RF_OPERATION_SIZE];
  char agent_id[RF_SMALL_SIZE];
  char notice_buf[96];
  char stats_lines[14][128];
  size_t stats_n;
  int stats_open;
  /* Reply inspector: the quoted root revealed by tapping a "· reply" row. */
  int reply_open;
  char reply_author[RF_TITLE_SIZE];
  char reply_body[RF_TEXT_SIZE];
  char reply_root[RF_ID_SIZE];
  /* Thread browsing: when view_root[0] is set, DETAIL renders the committed
   * replies under that root instead of the conversation history. */
  char view_root[RF_ID_SIZE];
  const char *notice;
} Pane;

typedef struct {
  SDL_Window *window;
  SDL_Renderer *renderer;
  SDL_Texture *backdrop;
  RFStore store;
#ifdef RF_NOC_CLIENT
  RFNocWorker *noc;
  unsigned noc_revision;
#endif
  int networked, fixture_write;
  const RFTheme *theme;
  /* Home, list, detail. `pane` is the context for one operation; outside
   * dispatch/draw/update it always points at the navigation leaf. */
  Pane panes[DETAIL + 1];
  Pane *pane;
  Screen leaf;
  Pane *captured, *hovered, *text_pane;
  int viewport_w, width, height, multi, offset;
  int mouse_x, down_x, down_offset, gesture;
  SDL_FingerID finger;
  int finger_active;
  unsigned frame;
  int dirty, next_frame, background, bake_budget;
  int fade, animate_feedback;
  Uint32 fade_started, enter_started;
  char outcome_buf[96];
  Ghost ghost;
  int slide, dir, entering;
  unsigned enter_t;
  Ink cache[CACHE];
  size_t ink_bytes;
  /* Bounded artwork cache; decoded RGBA arrives from the NOC worker. */
  SDL_Texture *media_tex[MEDIA_CACHE];
  char media_key[MEDIA_CACHE][MEDIA_KEY_SIZE];
  int media_w[MEDIA_CACHE], media_h[MEDIA_CACHE];
  unsigned media_tick[MEDIA_CACHE];
  unsigned media_clock;
#ifdef RF_BENCHMARK
  RFBench bench;
#endif
  /* Bounded LINE pack preview cache, keyed per (room, pack, asset) through
   * the same worker rings; kept in its own slots so picker browsing can
   * never evict conversation thumbnails and vice versa. */
  SDL_Texture *picker_tex[PICKER_MEDIA_CACHE];
  char picker_key[PICKER_MEDIA_CACHE][MEDIA_KEY_SIZE];
  int picker_w[PICKER_MEDIA_CACHE], picker_h[PICKER_MEDIA_CACHE];
  unsigned picker_tick[PICKER_MEDIA_CACHE];
  unsigned picker_clock;
} App;

static void boot(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static int pane_x(const App *app, Screen screen)
{
  return app->multi ? (int)screen * app->width - app->offset : 0;
}

static Pane *pane_at(App *app, int x)
{
  if (x < 0 || x >= app->viewport_w) return NULL;
  if (!app->multi) return &app->panes[app->leaf];
  int index = (x + app->offset) / app->width;
  return index <= (int)app->leaf ? &app->panes[index] : NULL;
}

static int strip_width(const App *app)
{
  return app->multi ? ((int)app->leaf + 1) * app->width : app->viewport_w;
}

static void pan_to(App *app, int offset)
{
  int max = strip_width(app) - app->viewport_w;
  if (max < 0) max = 0;
  if (offset < 0) offset = 0;
  if (offset > max) offset = max;
  if (offset != app->offset) {
    app->offset = offset;
    app->dirty = 1;
  }
}

static void reveal_leaf(App *app)
{
  pan_to(app, strip_width(app) - app->viewport_w);
}

static void stop_text(App *app)
{
  if (app->text_pane) {
    app->text_pane->writing = 0;
    app->text_pane->composition[0] = '\0';
    app->text_pane = NULL;
  }
  SDL_StopTextInput();
}

static void place_text_input(const App *app, SDL_Rect box)
{
  int w = 0, h = 0;
  SDL_GetWindowSize(app->window, &w, &h);
  box.x += pane_x(app, app->text_pane->screen);
  SDL_Rect ime = { (int)((double)box.x * w / app->viewport_w),
                   (int)((double)box.y * h / app->height),
                   (int)((double)box.w * w / app->viewport_w),
                   (int)((double)box.h * h / app->height) };
  SDL_SetTextInputRect(&ime);
}

static void start_text(App *app, SDL_Rect box)
{
  if (app->text_pane != app->pane) stop_text(app);
  app->text_pane = app->pane;
  place_text_input(app, box);
  SDL_StartTextInput();
}

static const char *module_name(RFModule module)
{
  return module == RF_MESS ? "MESS" : "FLOOR";
}

static void destroy_texture(SDL_Texture *texture)
{
  if (texture) SDL_DestroyTexture(texture);
}

static void release_textures(App *app)
{
  for (int i = 0; i < CACHE; ++i) {
    destroy_texture(app->cache[i].texture);
    app->cache[i].texture = NULL;
    app->cache[i].bytes = 0;
  }
  app->ink_bytes = 0;
  for (int i = 0; i < MEDIA_CACHE; ++i) {
    destroy_texture(app->media_tex[i]); app->media_tex[i] = NULL;
  }
  for (int i = 0; i < PICKER_MEDIA_CACHE; ++i) {
    destroy_texture(app->picker_tex[i]); app->picker_tex[i] = NULL;
  }
}

#ifdef RF_NOC_CLIENT
/* Partition the byte budget so opening a picker cannot evict chat art. */
static int texture_slot(SDL_Texture **textures, const unsigned *ticks, const int *widths,
                        const int *heights, int count, int w, int h)
{
  size_t used = (size_t)w * h * 4;
  if (used > RF_TEXTURE_BYTES / 2) return -1;
  int slot = -1;
  for (int i = 0; i < count; ++i) {
    if (!textures[i]) slot = i;
    else used += (size_t)widths[i] * heights[i] * 4;
  }
  while (slot < 0 || used > RF_TEXTURE_BYTES / 2) {
    int oldest = -1;
    for (int i = 0; i < count; ++i)
      if (textures[i] && (oldest < 0 || ticks[i] < ticks[oldest])) oldest = i;
    if (oldest < 0) return -1;
    slot = oldest;
    used -= (size_t)widths[slot] * heights[slot] * 4;
    destroy_texture(textures[slot]); textures[slot] = NULL;
  }
  return slot;
}

/* Artwork keys are built and matched with the parts.h media-key helpers so
 * the layout stays defined in one place. */
static int media_cache_find(const App *app, const char *key)
{
  for (int i = 0; i < MEDIA_CACHE; ++i)
    if (app->media_tex[i] && !strcmp(app->media_key[i], key)) return i;
  return -1;
}

static void media_cache_put(App *app, const char *key, unsigned char *rgba,
                            int w, int h)
{
  int slot = texture_slot(app->media_tex, app->media_tick, app->media_w, app->media_h,
                          MEDIA_CACHE, w, h);
  if (slot < 0) { free(rgba); return; }
  SDL_Texture *tex = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_ABGR8888,
                                       SDL_TEXTUREACCESS_STATIC, w, h);
  int ok = tex && SDL_UpdateTexture(tex, NULL, rgba, (size_t)w * 4) == 0;
  free(rgba);
  if (!ok) {
    boot("media: upload failed: %s\n", SDL_GetError());
    destroy_texture(tex);
    return;
  }
#ifdef RF_TRACE_FRAMES
  boot("media: uploaded %dx%d\n", w, h);
#endif
  app->media_tex[slot] = tex;
  app->dirty = 1;
  (void)snprintf(app->media_key[slot], sizeof app->media_key[0], "%s", key);
  app->media_w[slot] = w;
  app->media_h[slot] = h;
  app->media_tick[slot] = ++app->media_clock;
}

/* LINE pack preview cache: the same bounded LRU shape as the message
 * artwork cache, in its own slots. Keys are rf_media_key_of(room,
 * "pack:<pack>/<asset>", 0); lookups are exact matches, so the picker never
 * reads a message artwork slot and the message renderer never reads a
 * picker slot. */
static int picker_cache_find(const App *app, const char *key)
{
  for (int i = 0; i < PICKER_MEDIA_CACHE; ++i)
    if (app->picker_tex[i] && !strcmp(app->picker_key[i], key)) return i;
  return -1;
}

static void picker_cache_put(App *app, const char *key, unsigned char *rgba,
                             int w, int h)
{
  int slot = texture_slot(app->picker_tex, app->picker_tick, app->picker_w, app->picker_h,
                          PICKER_MEDIA_CACHE, w, h);
  if (slot < 0) { free(rgba); return; }
  SDL_Texture *tex = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_ABGR8888,
                                       SDL_TEXTUREACCESS_STATIC, w, h);
  if (!tex) { free(rgba); return; }
  SDL_UpdateTexture(tex, NULL, rgba, (size_t)w * 4);
  free(rgba);
  app->picker_tex[slot] = tex;
  (void)snprintf(app->picker_key[slot], sizeof app->picker_key[0], "%s", key);
  app->picker_w[slot] = w;
  app->picker_h[slot] = h;
  app->picker_tick[slot] = ++app->picker_clock;
}
#endif

typedef struct { char *buf; size_t cap; size_t used; } BodyOut;

/* Render-loop-safe part projection: text and unavailable emoji become text;
 * available emoji skip the text because they draw as artwork thumbnails. */
static int body_part(const RFPart *p, void *ctx)
{
  BodyOut *out = ctx;
  if (p->kind == 'e' && p->avail) return 0;
  if (out->used + p->len + 1 > out->cap) return 1;
  memcpy(out->buf + out->used, p->data, p->len);
  out->used += p->len;
  out->buf[out->used] = 0;
  return 0;
}

#ifdef RF_NOC_CLIENT
typedef struct { App *app; const RFEntry *item; int index; } PfCtx;

static int pf_part(const RFPart *p, void *ctx)
{
  PfCtx *pc = ctx;
  if (p->kind == 'e' && p->avail) {
    char key[MEDIA_KEY_SIZE];
    (void)rf_media_key_of(key, sizeof key, pc->app->pane->thread, pc->item->id, pc->index);
    if (media_cache_find(pc->app, key) < 0)
      rf_noc_worker_media_request(pc->app->noc, pc->app->pane->thread, pc->item->id,
                                  pc->index);
  }
  pc->index++;
  return 0;
}

/* Prefetch artwork for the visible window only; the worker owns fetching and
 * decoding so the render loop stays free of network I/O. */
static void prefetch_entries(App *app)
{
  if (!app->networked || !app->noc) return;
  for (int i = 0; i < app->pane->win_n; ++i) {
    const RFEntry *item = &app->pane->win_entries[i];
    if (!item->id[0]) continue;
    PfCtx pc = { app, item, 0 };
    if (item->parts[0]) (void)rf_parts_walk(item->parts, pf_part, &pc);
    if (item->media_available) {
      char key[MEDIA_KEY_SIZE];
      (void)rf_media_key_of(key, sizeof key, app->pane->thread, item->id, -1);
      if (media_cache_find(app, key) < 0)
        rf_noc_worker_media_request(app->noc, app->pane->thread, item->id, -1);
    }
  }
}

static void reap_media(App *app)
{
  if (!app->networked || !app->noc) return;
  char thread[RF_ID_SIZE], event[512], key[MEDIA_KEY_SIZE];
  int part, w, h;
  unsigned char *rgba = NULL;
  while (rf_noc_worker_media_take(app->noc, thread, event, &part, &rgba,
                                  &w, &h)) {
    /* Pack previews route to the picker's own bounded cache; message
     * artwork keeps its existing reap path untouched. */
    if (rf_pack_media_event_is(event)) {
      (void)rf_media_key_of(key, sizeof key, thread, event, part);
      if (picker_cache_find(app, key) >= 0) free(rgba);
      else {
        picker_cache_put(app, key, rgba, w, h);
        app->dirty = 1; /* redraw the picker row with the fresh thumbnail */
      }
      continue;
    }
    (void)rf_media_key_of(key, sizeof key, thread, event, part);
    if (media_cache_find(app, key) >= 0) free(rgba);
    else media_cache_put(app, key, rgba, w, h);
  }
}
#endif

static void label(App *app, const char *text, int x, int y, int width,
                  int size, int lines, int bold, SDL_Color color)
{
  if (!text[0] || width <= 0) return;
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
#ifdef RF_BENCHMARK
    ++app->bench.misses;
#endif
    SDL_Texture *texture = rf_text_bake(app->renderer, text, size, width, lines, bold);
    if (!texture) return;
    int tw, th;
    if (SDL_QueryTexture(texture, NULL, NULL, &tw, &th) != 0 || tw <= 0 || th <= 0 ||
        (size_t)tw > RF_TEXT_BYTES / 4 / (size_t)th) { destroy_texture(texture); return; }
    size_t bytes = (size_t)tw * th * 4;
    app->ink_bytes -= old->bytes;
    destroy_texture(old->texture);
    old->texture = NULL;
    while (app->ink_bytes + bytes > RF_TEXT_BYTES) {
      Ink *victim = NULL;
      for (size_t i = 0; i < CACHE; ++i) {
        Ink *item = &app->cache[i];
        if (item->texture && (!victim || item->used < victim->used)) victim = item;
      }
      if (!victim) break;
      app->ink_bytes -= victim->bytes;
      destroy_texture(victim->texture);
      victim->texture = NULL;
      victim->bytes = 0;
    }
    old->bytes = bytes;
    app->ink_bytes += bytes;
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

static void fmt_age(char *out, size_t size, int64_t t)
{
  int64_t now = (int64_t)time(NULL), d = t > 0 ? now - t : -1;
  if (d < 0) (void)snprintf(out, size, "--");
  else if (d < 60) (void)snprintf(out, size, "%llds ago", (long long)d);
  else if (d < 3600) (void)snprintf(out, size, "%lldm ago", (long long)(d / 60));
  else if (d < 86400) (void)snprintf(out, size, "%lldh ago", (long long)(d / 3600));
  else (void)snprintf(out, size, "%lldd ago", (long long)(d / 86400));
}

static int row_height(const App *app) { return app->pane->screen == LIST ? 60 : 86; }
static int area_height(const App *app) { return app->height - HEAD - FOOT; }

/* NOC-connected FLOOR lists render the session run model instead of raw
 * threads; the control strip and search field shift the list window down. */
static int sessions_mode(const App *app)
{
  return app->pane->screen == LIST && app->networked && app->pane->module == RF_FLOOR;
}
/* MESS conversation service filter (NOC web parity): provider chips over
 * the committed conversation window. The synthetic preview has no
 * providers, so the control only appears with a NOC profile. Values are
 * the lowercase provider ids stored in threads.provider; "" means all. */
#define SERVICE_PREF "mess.service"
static const char *const service_values[] = { "", "line", "imessage", "matrix" };
static const char *const service_labels[] = { "ALL", "LINE", "iMessage", "Matrix" };
static int service_filter_on(const App *app)
{
  return app->pane->screen == LIST && app->pane->module == RF_MESS && app->networked;
}
static int list_top(const App *app)
{
  return HEAD + (sessions_mode(app) ? CTRL_H + (app->pane->search_on ? SRCH_H : 0) :
                 service_filter_on(app) ? CTRL_H : 0);
}
static int list_height(const App *app)
{
  return area_height(app) - (list_top(app) - HEAD);
}
// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
static SDL_Rect chip_box(const App *app, int i)
{
  int step = (app->width - 32) / 4;
  return (SDL_Rect){ 16 + i * step, HEAD + 2, step - 4, 30 };
}
static SDL_Rect search_box(const App *app)
{ return (SDL_Rect){ 16, HEAD + CTRL_H + 2, app->width - 32, SRCH_H - 4 }; }
static size_t total_rows(const App *app)
{
  return app->pane->screen == DETAIL
    ? (size_t)(app->pane->count + (long)app->pane->pending_n) : (size_t)app->pane->count;
}

/* Gentle smoothstep for the slide. */
static double ease(double p) { return p * p * (3.0 - 2.0 * p); }

static SDL_Rect back_box(void) { return (SDL_Rect){ 12, 10, 72, 50 }; }
static SDL_Rect finish_box(const App *app)
{ return (SDL_Rect){ 24, app->height - FOOT - 48, 158, 36 }; }
static SDL_Rect card_box(const App *app, int i)
{
  int compact = app->height < 560;
  int top = compact ? 126 : 211, gap = compact ? 6 : 21;
  int h = (finish_box(app).y - 2 - top - gap) / 2;
  if (h > 101) h = 101;
  return (SDL_Rect){ 23, top + i * (h + gap), app->width - 46, h };
}
static SDL_Rect stats_close_box(const App *app)
{ return (SDL_Rect){ (app->width - 80) / 2, app->height - 92, 80, 30 }; }
static SDL_Rect composer_box(const App *app)
{ return (SDL_Rect){ 15, app->height - FOOT + 25, app->width - 119, 35 }; }
static SDL_Rect queue_box(const App *app)
{ return (SDL_Rect){ app->width - 96, app->height - FOOT + 25, 83, 35 }; }
static SDL_Rect reply_plate(void) { return (SDL_Rect){ 12, 70, 336, 280 }; }
static SDL_Rect reply_close_box(void) { return (SDL_Rect){ 128, 306, 80, 30 }; }
/* LINE pack picker overlay geometry. The open button sits in the footer band
 * to the right of the status line so the composer box itself is untouched;
 * rows are a bounded window read from committed state, never fetched here. */
#define PICKER_ROW_H 44
#define PICKER_TOP 104
static SDL_Rect picker_open_box(const App *app)
{ return (SDL_Rect){ 272, app->height - 63, 72, 22 }; }
static SDL_Rect picker_plate(const App *app)
{ return (SDL_Rect){ 12, 60, 336, app->height - 120 }; }
static SDL_Rect picker_row_box(int i)
{ return (SDL_Rect){ 24, PICKER_TOP + i * PICKER_ROW_H, 312, 40 }; }
static int picker_button_row(const App *app) { return app->height - 100; }
static SDL_Rect picker_close_box(const App *app)
{ return (SDL_Rect){ 140, picker_button_row(app), 80, 30 }; }
static SDL_Rect picker_import_box(const App *app)
{ return (SDL_Rect){ 24, picker_button_row(app), 100, 30 }; }
static SDL_Rect picker_back_box(const App *app)
{ return (SDL_Rect){ 236, picker_button_row(app), 100, 30 }; }
static int picker_row_cap(const App *app)
{
  int cap = (picker_button_row(app) - PICKER_TOP - 8) / PICKER_ROW_H;
  if (cap < 1) cap = 1;
  if (cap > RF_PAGE_MAX) cap = RF_PAGE_MAX;
  return cap;
}

static SDL_Rect reply_thread_box(void) { return (SDL_Rect){ 216, 306, 124, 30 }; }

/* Committed reply count under the quoted root; drives the reply inspector's
 * "REPLIES n" affordance. A small immediate COUNT(*) on the thread_replies
 * key prefix — the render loop never fetches thread relations itself. */
static long reply_thread_count(App *app)
{
  long count = 0;
  if (!app->pane->reply_root[0] ||
      rf_store_thread_reply_count(&app->store, app->pane->module, app->pane->thread,
                                  app->pane->reply_root, &count) != SQLITE_OK)
    return 0;
  return count;
}

typedef enum {
  ELEM_NONE = 0, ELEM_BACK, ELEM_QUEUE, ELEM_COMPOSER,
  ELEM_FINISH, ELEM_MESS, ELEM_FLOOR,
  ELEM_SCOPE, ELEM_SORT, ELEM_UNREAD, ELEM_FIND, ELEM_ROWS = 64,
  ELEM_TOOL0 = 1024, ELEM_STATCLOSE = 1030, ELEM_REPLYCLOSE = 1031,
  /* Service chips follow the reply-inspector close button; the service-filter
   * slice originally claimed 1031, renumbered here to keep both sets. */
  ELEM_SERVICE0 = 1032,
  /* LINE pack picker: open button, overlay close, gated import, and back-to-
   * catalog. Pack/asset rows are hit-tested by geometry, not per-row ids.
   * ELEM_PICKERCLEAR reuses the open-button box: while a sticker is attached
   * it clears the selection instead of opening the picker. */
  ELEM_PICKER = 1036, ELEM_PICKERCLOSE = 1037, ELEM_PICKERIMPORT = 1038,
  ELEM_PICKERBACK = 1039, ELEM_PICKERCLEAR = 1040,
  /* Thread-browsing entry point in the reply inspector; renumbered from
   * 1036 to 1041 because the compose-rich picker now owns 1036-1040. */
  ELEM_THREADOPEN = 1041
} Elem;

static RFState state_for(const App *app, int id)
{
  if (app->pane->pressed == id) return RF_STATE_PRESSED;
  if (app->pane->hover == id) return RF_STATE_HOVER;
  return RF_STATE_NORMAL;
}

/* Row context handed to the generic list model: one per view (live or the
 * frozen ghost), so the same model serves both screens during a slide. */
typedef struct {
  App *app;
  const View *view;
  int outgoing;
} RowCtx;

static long row_count(void *ctx)
{
  const RowCtx *rc = ctx;
  if (!rc->view) return (long)total_rows(rc->app);
  const View *v = rc->view;
  return v->screen == DETAIL ? v->count + (long)v->pending_n : v->count;
}

static int row_h(void *ctx)
{
  const RowCtx *rc = ctx;
  return !rc->view ? row_height(rc->app) : rc->view->screen == LIST ? 60 : 86;
}

static RFRowSource row_source(const App *app)
{
  if (app->pane->screen == HOME) return (RFRowSource){ 0 };
  if (sessions_mode(app)) return (RFRowSource){ .kind = RF_ROWS_SESSIONS,
    .n = (int)app->pane->smodel.count, .units = app->pane->smodel.units };
  if (app->pane->screen == LIST) return (RFRowSource){ .kind = RF_ROWS_THREADS,
    .first = app->pane->win_first, .n = app->pane->win_n, .threads = app->pane->win_threads };
  return (RFRowSource){ .kind = RF_ROWS_ENTRIES, .first = app->pane->win_first,
    .n = app->pane->win_n, .entries = app->pane->win_entries, .pending = app->pane->win_pending,
    .pending_n = app->pane->pending_n };
}

/* Preparation runs after input and physics, never during a draw. */
static void prepare_rows(App *app)
{
  RFRowSource source = row_source(app);
  if (source.kind != RF_ROWS_THREADS && source.kind != RF_ROWS_ENTRIES) return;
  int area = app->pane->screen == LIST ? list_height(app) : area_height(app);
  RFRange visible = rf_visible((int)app->pane->lv.pos, area, row_height(app), total_rows(app));
  RFRange span = rf_rows_span(source.kind, (size_t)app->pane->count, visible);
  if (span.first >= span.end || (rf_rows_slot(source, (long)span.first) >= 0 &&
                                 rf_rows_slot(source, (long)span.end - 1) >= 0)) return;
  /* Keep visible rows in the page; trim overscan first on tall displays. */
  int visible_rows = (int)(span.end - span.first);
  int over = visible_rows >= WIN_ROWS ? 0 : (WIN_ROWS - visible_rows) / 2;
  if (over > WIN_OVER) over = WIN_OVER;
  long want = span.first > (size_t)over ? (long)span.first - over : 0;
  int need = visible_rows + 2 * over;
  if (need > WIN_ROWS) need = WIN_ROWS;
  size_t got = 0;
#ifdef RF_BENCHMARK
  Uint64 began = SDL_GetPerformanceCounter();
#endif
  int rc2 = app->pane->screen == LIST ?
    (service_filter_on(app) && app->pane->service[0] ?
      rf_store_threads_at_service(&app->store, app->pane->module, app->pane->service, want,
                                  app->pane->win_threads, (size_t)need, &got) :
      rf_store_threads_at(&app->store, app->pane->module, want,
                          app->pane->win_threads, (size_t)need, &got)) :
    app->pane->view_root[0] ?
      rf_store_thread_replies_at(&app->store, app->pane->module, app->pane->thread,
                                 app->pane->view_root, want, app->pane->win_entries,
                                 (size_t)need, &got) :
      rf_store_entries_at(&app->store, app->pane->module, app->pane->thread, want,
                          app->pane->win_entries, (size_t)need, &got);
#ifdef RF_BENCHMARK
  app->bench.sql += SDL_GetPerformanceCounter() - began;
  ++app->bench.fetches;
#endif
  if (rc2 == SQLITE_OK) {
    app->pane->win_first = (int)want;
    app->pane->win_n = (int)got;
#ifdef RF_NOC_CLIENT
    if (app->pane->screen == DETAIL && app->pane->module == RF_MESS) prefetch_entries(app);
#endif
  } else {
    app->pane->notice = "Local database error";
  }
}

static RFState row_state(void *ctx, int row)
{
  const RowCtx *rc = ctx;
  return rc->outgoing ? RF_STATE_NORMAL : state_for(rc->app, ELEM_ROWS + row);
}

/* Reactions summary for one message, built only from committed SQLite state.
 * The render loop never fetches, decodes or parses reactions; this is a small
 * index-local read. Reaction keys are grouped and rendered as key×count.
 * The bound matches the worker's per-message reaction budget. */
#define REACTION_SUMMARY_MAX 16

static int reactions_summary(RFStore *store, RFModule module,
                             const char *thread, const char *entry,
                             char *out, size_t cap)
{
  RFReaction rows[REACTION_SUMMARY_MAX];
  size_t n = 0, used = 0;
  out[0] = 0;
  if (rf_store_reactions_at(store, module, thread, entry, rows,
                            REACTION_SUMMARY_MAX, &n) != SQLITE_OK)
    return 0;
  for (size_t i = 0; i < n; ++i) {
    int seen = 0, count = 0;
    for (size_t j = 0; j < n; ++j) {
      if (strcmp(rows[j].key, rows[i].key)) continue;
      ++count;
      if (j < i) seen = 1;
    }
    if (seen) continue;
    int wrote = count > 1
      ? snprintf(out + used, cap - used, "%s%s×%d",
                 used ? " " : "", rows[i].key, count)
      : snprintf(out + used, cap - used, "%s%s", used ? " " : "", rows[i].key);
    if (wrote < 0 || (size_t)wrote >= cap - used) break;
    used += (size_t)wrote;
  }
  return (int)used;
}

/* UI labels for the durable outbox states. SPEC: preserve the canonical
 * receipt states and never let a local pending imply delivery; UNKNOWN is
 * the uncertain outcome the worker resolves with a status lookup before
 * any re-dispatch, and FAILED is the only state a tap can retry. */
static const char *outbox_label(RFSendState status)
{
  switch (status) {
    case RF_QUEUED: return "QUEUED";
    case RF_SENDING: return "SENDING";
    case RF_UNKNOWN: return "OUTCOME UNKNOWN";
    case RF_ACCEPTED: return "SENT";
    case RF_FAILED: return "FAILED";
  }
  return "QUEUED";
}

static void draw_row(void *ctx, SDL_Renderer *renderer, const RFTheme *theme,
                     int row, int y, int width, int dx)
{
  int extra = width - WIDTH;
  RowCtx *rc = ctx;
  App *app = rc->app;
  int height = row_h(ctx);
  const RFRowSource rows = rc->view->rows;
  if (rows.kind == RF_ROWS_SESSIONS) {
    int idx = rf_rows_slot(rows, row);
    if (idx < 0) return;
    const RFUnit *u = &rows.units[idx];
    rf_plate(renderer, (SDL_Rect){ 16 + dx, y + 4, width - 32, height - 9 },
             theme, row_state(ctx, row));
    if (u->unread) rf_fill(renderer, (SDL_Rect){ 22 + dx, y + 12, 6, 6 }, theme->signal);
    char age[32];
    fmt_age(age, sizeof age, u->updated);
    label(app, u->title, 36 + dx, y + 10, 196 + extra, 16, 1, 1, theme->ink);
    label(app, u->status[0] ? u->status : "idle", width - 120 + dx, y + 12, 96, 12, 1, 1, theme->signal);
    label(app, u->agent[0] ? u->agent : "adhoc", 36 + dx, y + 34, 180 + extra, 12, 1, 0, theme->dim);
    label(app, age, width - 120 + dx, y + 34, 96, 12, 1, 0, theme->dim);
    return;
  }
  if (rows.kind == RF_ROWS_THREADS) {
    int idx = rf_rows_slot(rows, row);
    if (idx < 0) return;
    const RFThread *item = &rows.threads[idx];
    rf_plate(renderer, (SDL_Rect){ 16 + dx, y + 4, width - 32, height - 9 },
             theme, row_state(ctx, row));
    label(app, item->title, 33 + dx, y + 18, 265 + extra, 17, 1, 1, theme->ink);
    label(app, ">", width - 50 + dx, y + 18, 20, 15, 1, 1, theme->brass);
    /* MESS only: a small outbox marker projected from committed SQLite
     * state (one bounded index-local read per visible row, the same
     * pattern as the reaction summaries). Accepted sends never mark. */
    if (app->networked && rc->view->module == RF_MESS) {
      int urgent = 0;
      RFSendState mark = RF_QUEUED;
      if (rf_store_thread_send_state(&app->store, rc->view->module, item->id,
                                     (int64_t)time(NULL) - 86400,
                                     &urgent, &mark) == SQLITE_OK && urgent) {
        char text[48];
        (void)snprintf(text, sizeof text, "OUTBOX · %s", outbox_label(mark));
        label(app, text, 33 + dx, y + 40, 265, 12, 1, 0,
              mark == RF_FAILED ? theme->brass : theme->dim);
      }
    }
  } else if ((long)row < rc->view->count) {
    int idx = rf_rows_slot(rows, rc->view->count - 1 - (long)row);
    if (idx < 0) return;
    const RFEntry *item = &rows.entries[idx];
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, width - 34, height - 10 }, theme->plate);
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, 2, height - 10 }, theme->edge);
    char body[RF_TEXT_SIZE];
    const char *text = item->text;
    if (item->redacted) text = "[Message redacted]";
    else {
      size_t used;
      if (item->parts[0]) {
        BodyOut out = { body, sizeof body, 0 };
        body[0] = 0;
        (void)rf_parts_walk(item->parts, body_part, &out);
        used = out.used;
      } else used = (size_t)snprintf(body, sizeof body, "%s", text);
      if (item->edited && used + 9 < sizeof body)
        (void)snprintf(body + used, sizeof body - used, " · edited");
      if (item->media_kind[0] && used + 9 < sizeof body)
        (void)snprintf(body + used, sizeof body - used, " · %s",
                       item->media_name[0] ? item->media_name : item->media_kind);
      if (item->media_kind[0] && !item->media_available &&
          used + 14 < sizeof body)
        (void)snprintf(body + used, sizeof body - used, " (unavailable)");
      if (item->reply_to[0] && used + 8 < sizeof body)
        (void)snprintf(body + used, sizeof body - used, " · reply");
      if (item->thread_root[0])
        (void)snprintf(body, sizeof body, "↳ %s", text);
      /* Append committed reactions (MESS only): a bounded, index-local SQLite
       * read, so the render loop still performs no reaction fetch or parse.
       * Thread-browsing rows carry no reactions and skip the read. */
      if (app->pane->module == RF_MESS && !app->pane->view_root[0]) {
        char summary[256];
        size_t len = strlen(body);
        if (reactions_summary(&app->store, app->pane->module, app->pane->thread, item->id,
                              summary, sizeof summary) &&
            len + strlen(summary) + 2 < sizeof body)
          (void)snprintf(body + len, sizeof body - len, " %s", summary);
      }
      text = body;
    }
    label(app, item->author, 32 + dx, y + 10, 270 + extra, 13, 1, 1, theme->brass);
    label(app, text, 32 + dx, y + 31, 293 + extra, 15, 2, 0,
          item->redacted ? theme->dim : theme->ink);
#ifdef RF_NOC_CLIENT
    {
      int matches = 0, drawn = 0, tx = 32 + dx;
      for (int i = 0; i < MEDIA_CACHE; ++i) {
        if (!app->media_tex[i] || !rf_media_key_match(app->media_key[i], rc->view->thread, item->id))
          continue;
        ++matches;
        if (drawn == 6) continue;
        int th = 20;
        int tw = app->media_w[i] * th / (app->media_h[i] ? app->media_h[i] : 1);
        if (tw < 8) tw = 8;
        if (tw > 96) tw = 96;
        if (tx + tw > dx + width - 24) break;
        SDL_Rect dst = { tx, y + 61, tw, th };
        SDL_RenderCopy(renderer, app->media_tex[i], NULL, &dst);
        tx += tw + 6;
        ++drawn;
      }
      if (matches > drawn) {
        char more[16];
        (void)snprintf(more, sizeof more, "+%d", matches - drawn);
        label(app, more, tx, y + 63, 40, 12, 1, 0, theme->dim);
      }
    }
#endif
  } else {
    long q = (long)row - rc->view->count;
    if (q < 0 || (size_t)q >= rows.pending_n) return;
    const RFSend *item = &rows.pending[rows.pending_n - (size_t)q - 1];
    rf_plate(renderer, (SDL_Rect){ 43 + dx, y + 5, width - 60, height - 10 },
             theme, RF_STATE_NORMAL);
    const char *state = "YOU / LOCAL OUTBOX";
    if (app->networked) state = outbox_label(item->status);
    label(app, state, 61 + dx, y + 11, 200, 13, 1, 1,
          app->networked && item->status == RF_FAILED ? theme->brass
                                                      : theme->signal);
    /* Retry affordance: FAILED is the one state a tap can act on; the tap
     * re-queues the same durable operation for the worker's status lookup
     * before any re-dispatch (see click()). */
    if (app->networked && item->status == RF_FAILED)
      label(app, "RETRY ›", 281 + dx, y + 11, 57, 13, 1, 1, theme->brass);
    label(app, item->text, 61 + dx, y + 34, 263 + extra, 15, 2, 0, theme->ink);
  }
}

static RFListModel make_model(RowCtx *ctx)
{
  RFListModel model;
  model.ctx = ctx;
  model.count = row_count;
  model.row_height = row_h;
  model.draw_row = draw_row;
  return model;
}
static SDL_Rect tool_box(const App *app, int i)
{
  int step = (app->width - 40) / 5;
  return (SDL_Rect){ 16 + i * step, 90, step - 4, 18 };
}

/* FLOOR session detail shows an action toolbar mirroring the NOC web gates. */
static int tools_visible(const App *app)
{
  return app->networked && app->pane->module == RF_FLOOR &&
    app->pane->screen == DETAIL && app->pane->session_detail;
}
static int tools_hit(App *app, int x, int y)
{
  if (!tools_visible(app)) return ELEM_NONE;
  for (int i = 0; i < 5; ++i)
    if (inside(tool_box(app, i), x, y)) return ELEM_TOOL0 + i;
  return ELEM_NONE;
}

#ifdef RF_NOC_CLIENT
static void tool_action(App *app, int tool)
{
  char path[512];
  char body[2048] = { 0 };
  if (rf_noc_worker_busy(app->noc)) {
    app->pane->notice = "Action in flight";
    return;
  }
  const char *kind = NULL;
  switch (tool) {
    case 0:
      (void)snprintf(path, sizeof path, "/api/pi-sessions/%s/read", app->pane->thread);
      kind = "read";
      break;
    case 1:
      if (!app->pane->request_id[0] || !app->pane->can_wrap) {
        app->pane->notice = "Wrap-up not available";
        return;
      }
      (void)snprintf(path, sizeof path, "/api/requests/%s/wrap-up", app->pane->request_id);
      kind = "wrap-up";
      break;
    case 2:
      if (!app->pane->request_id[0] || !app->pane->can_cancel) {
        app->pane->notice = "Cancel not available";
        return;
      }
      {
        Uint32 now = SDL_GetTicks();
        if (!app->pane->cancel_armed || SDL_TICKS_PASSED(now, app->pane->cancel_until)) {
          app->pane->cancel_until = now + CANCEL_CONFIRM_MS;
          app->pane->cancel_armed = 1;
          app->dirty = 1;
          return;
        }
      }
      app->pane->cancel_armed = 0;
      (void)snprintf(path, sizeof path, "/api/requests/%s/cancel", app->pane->request_id);
      kind = "cancel";
      break;
    case 3:
      if (app->pane->stats_open) {
        app->pane->stats_open = 0;
        app->dirty = 1;
        return;
      }
      if (app->pane->stats_n) {
        app->pane->stats_open = 1;
        app->dirty = 1;
        return;
      }
      (void)snprintf(path, sizeof path, "%s", app->pane->thread);
      kind = "statistics";
      break;
    default:
      app->pane->steer = !app->pane->steer;
      app->dirty = 1;
      return;
  }
  if (!rf_noc_worker_action(app->noc, kind, path, body[0] ? body : NULL))
    app->pane->notice = "Could not queue action";
  app->dirty = 1;
}
#else
static void tool_action(App *app, int tool) { (void)app; (void)tool; }
#endif

/* ---- LINE pack picker (compose rich) -------------------------------------
 * The overlay never touches the network or parses JSON on the render thread:
 * the NOC worker fetches the room's pack catalog and each pack's assets
 * off-thread (noc_sync.c) and stages them in SQLite, and this code reads only
 * committed rows in bounded windows. Selecting a sticker replaces the
 * composition (it is sent alone, with empty text); selecting an inline emoji
 * appends a [LINE emoji N] placeholder to the draft and records its pack and
 * asset, resolved into text + artwork offsets at queue time exactly like the
 * NOC web composer. The two selections are mutually exclusive. */

/* Prefetch pack-media previews for the visible asset rows only, mirroring
 * the SPEC prefetch contract for message artwork: duplicates and overflow
 * are dropped by the worker's bounded rings rather than queued, and rows
 * past the cache bound simply stay name-only. Runs whenever the picker
 * refreshes from committed state, so previews start as soon as the asset
 * list lands (and again after a re-fetch). */
static void picker_prefetch(App *app)
{
#ifdef RF_NOC_CLIENT
  if (!app->networked || !app->noc || app->pane->picker_view != 2) return;
  int cap = picker_row_cap(app);
  if (cap > PICKER_MEDIA_CACHE) cap = PICKER_MEDIA_CACHE;
  size_t n = app->pane->picker_assets_n < (size_t)cap
    ? app->pane->picker_assets_n : (size_t)cap;
  for (size_t i = 0; i < n; ++i) {
    char event[RF_PACK_MEDIA_EVENT_SIZE], key[MEDIA_KEY_SIZE];
    if (rf_pack_media_event_of(event, sizeof event, app->pane->picker_pack,
                               app->pane->picker_assets[i].id) != 0)
      continue;
    (void)rf_media_key_of(key, sizeof key, app->pane->thread, event, 0);
    if (picker_cache_find(app, key) < 0)
      (void)rf_noc_worker_pack_media_request(app->noc, app->pane->thread,
                                             app->pane->picker_pack,
                                             app->pane->picker_assets[i].id);
  }
#else
  (void)app;
#endif
}

static void picker_refresh(App *app)
{
  if (!app->pane->picker_view) return;
  size_t n = 0;
  /* Always refresh the catalog so the selected pack's imported flag stays
   * current after a gated import re-fetches it worker-side. */
  app->pane->picker_pack_total = 0;
  (void)rf_store_pack_count(&app->store, app->pane->thread, &app->pane->picker_pack_total);
  (void)rf_store_packs_at(&app->store, app->pane->thread, 0, app->pane->picker_packs,
                          RF_PAGE_MAX, &n);
  app->pane->picker_packs_n = n;
  if (app->pane->picker_view == 2 && app->pane->picker_pack[0]) {
    size_t an = 0;
    app->pane->picker_asset_total = 0;
    (void)rf_store_pack_asset_count(&app->store, app->pane->thread, app->pane->picker_pack,
                                    &app->pane->picker_asset_total);
    (void)rf_store_pack_assets_at(&app->store, app->pane->thread, app->pane->picker_pack, 0,
                                  app->pane->picker_assets, RF_PAGE_MAX, &an);
    app->pane->picker_assets_n = an;
  }
  picker_prefetch(app);
}

/* Whether the currently selected pack is already imported; unknown packs are
 * treated as imported so the import affordance never shows for them. */
static int picker_pack_imported(const App *app)
{
  for (size_t i = 0; i < app->pane->picker_packs_n; ++i)
    if (!strcmp(app->pane->picker_packs[i].id, app->pane->picker_pack))
      return app->pane->picker_packs[i].imported;
  return 1;
}

static void picker_fetch(App *app, const char *kind, const char *room,
                         const char *pack)
{
#ifdef RF_NOC_CLIENT
  if (!app->networked || !app->noc) return;
  if (rf_noc_worker_busy(app->noc)) { app->pane->notice = "Action in flight"; return; }
  if (!rf_noc_worker_action(app->noc, kind, room, pack))
    app->pane->notice = "Could not queue action";
#else
  (void)app; (void)kind; (void)room; (void)pack;
#endif
}

static void picker_open(App *app)
{
  app->pane->picker_view = 1;
  app->pane->picker_pack[0] = '\0';
  app->pane->picker_kind[0] = '\0';
  picker_refresh(app);                         /* committed rows first */
  picker_fetch(app, "packs", app->pane->thread, NULL); /* then refresh fresh */
  app->dirty = 1;
}

static void picker_close(App *app)
{
  app->pane->picker_view = 0;
  app->dirty = 1;
}

static void picker_select_pack(App *app, size_t index)
{
  if (app->pane->picker_view != 1 || index >= app->pane->picker_packs_n) return;
  (void)snprintf(app->pane->picker_pack, sizeof app->pane->picker_pack, "%s",
                 app->pane->picker_packs[index].id);
  (void)snprintf(app->pane->picker_kind, sizeof app->pane->picker_kind, "%s",
                 app->pane->picker_packs[index].kind);
  app->pane->picker_view = 2;
  picker_refresh(app);
  picker_fetch(app, "pack-assets", app->pane->thread, app->pane->picker_pack);
  app->dirty = 1;
}

/* Attach the highlighted asset, then close the overlay so the composer shows
 * the result. A sticker replaces the composition and is sent alone; an inline
 * emoji is appended as a placeholder. */
static void picker_attach(App *app, size_t index)
{
  if (app->pane->picker_view != 2 || index >= app->pane->picker_assets_n) return;
  const RFPackAsset *asset = &app->pane->picker_assets[index];
  if (!strcmp(app->pane->picker_kind, "sticker")) {
    RFArtworkOut out;
    rf_artwork_init(&out, app->pane->artwork, sizeof app->pane->artwork);
    if (rf_artwork_add_sticker(&out, app->pane->picker_pack, asset->id) != 0) {
      app->pane->notice = "Sticker selection failed";
      return;
    }
    app->pane->draft[0] = '\0';
    app->pane->composition[0] = '\0';
    app->pane->emoji_n = 0;            /* a sticker is sent alone */
    app->pane->notice = "Sticker attached";
  } else {
    if (app->pane->emoji_n >= RF_ARTWORK_MAX) {
      app->pane->notice = "At most 16 custom emoji";
      return;
    }
    app->pane->artwork[0] = '\0';      /* switch from sticker to inline emoji */
    size_t used = strlen(app->pane->draft);
    const char *sep = used && app->pane->draft[used - 1] != ' ' ? " " : "";
    char token[32];
    int tn = snprintf(token, sizeof token, "%s[LINE emoji %zu]", sep,
                      app->pane->emoji_n + 1);
    if (tn < 0 || used + (size_t)tn + 1 > sizeof app->pane->draft) {
      app->pane->notice = "Draft full";
      return;
    }
    memcpy(app->pane->draft + used, token, (size_t)tn + 1);
    (void)snprintf(app->pane->emoji_tokens[app->pane->emoji_n].pack,
                   sizeof app->pane->emoji_tokens[app->pane->emoji_n].pack, "%s",
                   app->pane->picker_pack);
    (void)snprintf(app->pane->emoji_tokens[app->pane->emoji_n].asset,
                   sizeof app->pane->emoji_tokens[app->pane->emoji_n].asset, "%s",
                   asset->id);
    app->pane->emoji_n++;
    app->pane->notice = "Emoji attached";
  }
  picker_close(app);
}

#ifdef RF_NOC_CLIENT
/* Resolve the draft into the exact text and flat artwork to queue. A selected
 * sticker is sent alone with empty text; otherwise the [LINE emoji N]
 * placeholders are resolved by rf_compose_resolve (parts.h), mirroring the NOC
 * web composer's parseDraft. artwork is empty for a plain send. */
static void rf_compose_send(const App *app, char *text, size_t text_cap,
                            char *artwork, size_t artwork_cap)
{
  if (!text_cap) return;
  artwork[0] = '\0';
  if (app->pane->artwork[0]) {                 /* sticker: sent alone */
    text[0] = '\0';
    (void)snprintf(artwork, artwork_cap, "%s", app->pane->artwork);
    return;
  }
  if (!app->pane->emoji_n) {                   /* plain send */
    (void)snprintf(text, text_cap, "%s", app->pane->draft);
    return;
  }
  RFArtChoice choices[RF_ARTWORK_MAX];
  for (size_t i = 0; i < app->pane->emoji_n; ++i) {
    choices[i].pack = app->pane->emoji_tokens[i].pack;
    choices[i].asset = app->pane->emoji_tokens[i].asset;
  }
  RFArtworkOut out;
  rf_artwork_init(&out, artwork, artwork_cap);
  rf_compose_resolve(app->pane->draft, choices, app->pane->emoji_n, text, text_cap, &out);
}
#endif

/* Interactive element under a point; mirrors the hit order of click(). */
static int hit(App *app, int x, int y)
{
  if (app->pane->stats_open) {
    if (inside(stats_close_box(app), x, y))
      return ELEM_STATCLOSE;
    return ELEM_NONE;
  }
  if (app->pane->reply_open) {
    if (inside(reply_close_box(), x, y)) return ELEM_REPLYCLOSE;
    if (reply_thread_count(app) > 0 && inside(reply_thread_box(), x, y))
      return ELEM_THREADOPEN;
    return ELEM_NONE;
  }
  if (app->pane->picker_view) {
    /* The picker is a modal over the composer: swallow every other hit. */
    if (inside(picker_close_box(app), x, y)) return ELEM_PICKERCLOSE;
    if (app->pane->picker_view == 2) {
      if (inside(picker_back_box(app), x, y)) return ELEM_PICKERBACK;
      if (!picker_pack_imported(app) && inside(picker_import_box(app), x, y))
        return ELEM_PICKERIMPORT;
      int cap = picker_row_cap(app);
      size_t n = app->pane->picker_assets_n < (size_t)cap
        ? app->pane->picker_assets_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) return ELEM_ROWS + i;
    } else {
      int cap = picker_row_cap(app);
      size_t n = app->pane->picker_packs_n < (size_t)cap
        ? app->pane->picker_packs_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) return ELEM_ROWS + i;
    }
    return ELEM_NONE;
  }
  if (app->pane->screen == HOME) {
    if (inside(finish_box(app), x, y)) return ELEM_FINISH;
    for (int i = 0; i < 2; ++i)
      if (inside(card_box(app, i), x, y)) return i ? ELEM_FLOOR : ELEM_MESS;
    return ELEM_NONE;
  }
  if (inside(back_box(), x, y)) return ELEM_BACK;
  if (app->pane->screen == DETAIL) {
    int tool = tools_hit(app, x, y);
    if (tool != ELEM_NONE) return tool;
    if (app->pane->view_root[0]) return ELEM_NONE;
    if (app->fixture_write && app->pane->module == RF_MESS &&
        inside(picker_open_box(app), x, y))
      return app->pane->artwork[0] ? ELEM_PICKERCLEAR : ELEM_PICKER;
    if (inside(composer_box(app), x, y)) return ELEM_COMPOSER;
    if (inside(queue_box(app), x, y)) return ELEM_QUEUE;
    return ELEM_NONE;
  }
  if (sessions_mode(app)) {
    for (int i = 0; i < 4; ++i)
      if (inside(chip_box(app, i), x, y)) return ELEM_SCOPE + i;
    if (app->pane->search_on && inside(search_box(app), x, y)) return ELEM_FIND;
  }
  if (service_filter_on(app)) {
    for (int i = 0; i < 4; ++i)
      if (inside(chip_box(app, i), x, y)) return ELEM_SERVICE0 + i;
  }
  if (app->pane->count > 0 && y >= list_top(app) && y < list_top(app) + list_height(app) &&
      x >= 16 && x < app->width - 16) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->pane->lv, &model, list_top(app), y,
                           list_height(app));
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
    case ELEM_MESS: *out = card_box(app, 0); return 1;
    case ELEM_FLOOR: *out = card_box(app, 1); return 1;
    case ELEM_PICKER: *out = picker_open_box(app); return 1;
    case ELEM_PICKERCLEAR: *out = picker_open_box(app); return 1;
    case ELEM_PICKERCLOSE: *out = picker_close_box(app); return 1;
    case ELEM_PICKERIMPORT: *out = picker_import_box(app); return 1;
    case ELEM_PICKERBACK: *out = picker_back_box(app); return 1;
    case ELEM_THREADOPEN:
      if (app->pane->reply_open) { *out = reply_thread_box(); return 1; }
      break;
    default: break;
  }
  if (id >= ELEM_SCOPE && id <= ELEM_FIND && sessions_mode(app)) {
    *out = chip_box(app, id - ELEM_SCOPE); return 1;
  }
  if (id >= ELEM_SERVICE0 && id < ELEM_SERVICE0 + 4 && service_filter_on(app)) {
    *out = chip_box(app, id - ELEM_SERVICE0); return 1;
  }
  if (id >= ELEM_TOOL0 && id < ELEM_TOOL0 + 5 && tools_visible(app)) {
    *out = tool_box(app, id - ELEM_TOOL0); return 1;
  }
  if (app->pane->picker_view && id >= ELEM_ROWS && id < ELEM_ROWS + RF_PAGE_MAX) {
    *out = picker_row_box(id - ELEM_ROWS); return 1;
  }
  if (id >= ELEM_ROWS && app->pane->screen == LIST && app->pane->count > 0) {
    int i = id - ELEM_ROWS;
    if (i >= 0 && (long)i < app->pane->count) {
      int s = rf_scroll_clamp((int)app->pane->lv.pos, list_height(app),
                              row_height(app), total_rows(app));
      *out = (SDL_Rect){ 16, list_top(app) + i * row_height(app) - s + 4,
                         app->width - 32, row_height(app) - 9 };
      return 1;
    }
  }
  return 0;
}

static void home(App *app, int dx, int anim)
{
  int compact = app->height < 560;
  label(app, "PLANT CONTROL", 23 + dx, compact ? 69 : 116, app->width - 46,
        compact ? 23 : 29, 1, 1, app->theme->ink);
  label(app, "Select a department", 24 + dx, compact ? 99 : 158,
        app->width - 46, 16, 1, 0, app->theme->dim);
  static const char *const sections[] = { "MESS", "FLOOR" };
  static const char *const descriptions[] = {
    "Conversations and dispatch", "Runs and agent transcripts"
  };
  for (int i = 0; i < 2; ++i) {
    SDL_Rect box = card_box(app, i);
    box.x += dx;
    if (anim >= 0) box.y += rf_list_drop(anim - i * 2);
    rf_plate(app->renderer, box, app->theme,
             state_for(app, i ? ELEM_FLOOR : ELEM_MESS));
    int short_card = box.h < 66;
    int y = box.y + (short_card ? 7 : 16);
    if (box.h > 88)
      rf_fill(app->renderer, (SDL_Rect){ box.x + 18, box.y + 80, 5, 5 }, app->theme->signal);
    label(app, sections[i], box.x + 18, y, box.w - 70, short_card ? 16 : 24, 1, 1, app->theme->brass);
    if (box.h >= 50)
      label(app, descriptions[i], box.x + 18, box.y + (short_card ? 27 : 47),
            box.w - 70, 15, 1, 0, app->theme->ink);
    label(app, ">", box.x + box.w - 45, y, 27, short_card ? 15 : 22, 1, 1, app->theme->brass);
  }
}

/* The status dot is steady; only explicit interactions animate. */
static void draw_feedback(App *app)
{
  rf_fill(app->renderer, (SDL_Rect){ app->width - 21, app->height - FOOT + 8, 4, 4 },
          app->theme->signal);
  if (app->pane->pop_id != ELEM_NONE) {
    SDL_Rect box = { 0, 0, 0, 0 };
    if (box_for(app, app->pane->pop_id, &box)) {
      int grow = app->pane->pop_age + 1;
      SDL_Rect ring = { box.x - grow, box.y - grow,
                        box.w + grow * 2, box.h + grow * 2 };
      rf_ring(app->renderer, ring, app->theme->brass,
              (Uint8)(110 * (POP_FRAMES - app->pane->pop_age) / POP_FRAMES));
    }
  }
  if (app->fade > 0) {
    SDL_Color veil = app->theme->soot;
    veil.a = (Uint8)(255 * app->fade / FADE_FRAMES);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    rf_fill(app->renderer, (SDL_Rect){ 0, 0, app->width, app->height }, veil);
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
  }
}

/* One screen view at horizontal offset dx. `anim` frames since entering
 * (staggered build-in), `exitp` slide-out progress, `live` draws the
 * interactive chrome (back tint, finish badge, composer state). */
static void draw_screen(App *app, const View *v, int dx, int anim,
                        double exitp, int live)
{
  const RFTheme *theme = app->theme;
  rf_plate(app->renderer, (SDL_Rect){ 12 + dx, 10, app->width - 24, 50 }, theme, RF_STATE_NORMAL);
  label(app, v->screen == HOME ? "refAInery / FOUNDRY" : module_name(v->module),
        (v->screen == HOME ? 29 : 88) + dx, 22, app->width - (v->screen == HOME ? 55 : 109), 22, 1, 1, theme->brass);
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
  if (v->screen == DETAIL) label(app, v->title ? v->title : "", 16 + dx, 77, app->width - 32, 14, 1, 1, theme->ink);
  if (live && v->screen == DETAIL && tools_visible(app)) {
    static const char *const labels[] = { "READ", "WRAP", "CANCEL", "STATS", "STEER" };
    for (int i = 0; i < 5; ++i) {
      RFState state = state_for(app, ELEM_TOOL0 + i);
      if (i == 4 && app->pane->steer) state = RF_STATE_PRESSED;
      const char *text = labels[i];
      if (i == 2 && app->pane->cancel_armed) text = "CONFIRM";
      badge(app, (SDL_Rect){ tool_box(app, i).x + dx, tool_box(app, i).y, tool_box(app, i).w,
                             tool_box(app, i).h }, text, state);
    }
  }
  {
    RowCtx rc = { app, v, !live };
    RFListModel model = make_model(&rc);
    rf_list_draw(v->lv, &model, app->renderer, theme, v->top,
                 app->width, v->height, dx, anim, exitp);
  }
  if (live && service_filter_on(app)) {
    for (int i = 0; i < 4; ++i) {
      RFState state = state_for(app, ELEM_SERVICE0 + i);
      if (!strcmp(app->pane->service, service_values[i])) state = RF_STATE_PRESSED;
      /* "iMessage" needs the extra room a 12 px label gives in the chip. */
      SDL_Rect box = chip_box(app, i);
      rf_plate(app->renderer, box, theme, state);
      label(app, service_labels[i], box.x + 10, box.y + 9, box.w - 18, 12, 1, 1,
            theme->brass);
    }
  }
  if (live && sessions_mode(app)) {
    static const char *const scopes[] = { "RUNS", "PI" };
    static const char *const sorts[] = { "SUBMIT", "UPDATED" };
    badge(app, chip_box(app, 0), scopes[app->pane->q.scope == RF_SCOPE_MANAGED ? 0 : 1],
          state_for(app, ELEM_SCOPE));
    badge(app, chip_box(app, 1), sorts[app->pane->q.sort == RF_SORT_SUBMITTED ? 0 : 1],
          state_for(app, ELEM_SORT));
    badge(app, chip_box(app, 2), app->pane->q.unread ? "UNREAD" : "ALL",
          state_for(app, ELEM_UNREAD));
    badge(app, chip_box(app, 3), app->pane->search_on ? "CLOSE" : "FIND",
          state_for(app, ELEM_FIND));
    if (app->pane->search_on) {
      rf_plate(app->renderer, search_box(app), theme, RF_STATE_NORMAL);
      label(app, app->pane->search[0] ? app->pane->search : "Search sessions",
            search_box(app).x + 12, search_box(app).y + 8, app->width - 60, 13, 1, 0,
            app->pane->search[0] ? theme->ink : theme->dim);
    }
  }
  if (v->screen == DETAIL && !app->pane->view_root[0] &&
      (!app->networked || (live && app->pane->can_queue) ||
       (live && tools_visible(app)))) {
    int y = app->height - FOOT;
    SDL_Rect box = composer_box(app);
    box.x += dx;
    rf_plate(app->renderer, box, theme, state_for(app, ELEM_COMPOSER));
    const char *prompt = v->module == RF_MESS ? "Write a message" :
      app->networked && !app->pane->thread[0] ? "Write a goal" :
      app->pane->steer ? "Steer instruction" :
      app->pane->session_managed ? "Write a reply" : "Write a follow-up";
    if (live && app->pane->composition[0]) prompt = app->pane->composition;
    else if (live && app->pane->artwork[0]) prompt = "Sticker attached";
    else if (live && app->pane->draft[0]) prompt = app->pane->draft;
    label(app, prompt, 27 + dx, y + 33, app->width - 146, 14, 1, 0, theme->ink);
    SDL_Rect queue = queue_box(app);
    queue.x += dx;
    badge(app, queue, "Queue", state_for(app, ELEM_QUEUE));
  }
}

static View live_view(App *app)
{
  View v;
  v.screen = app->pane->screen;
  v.module = app->pane->module;
  v.count = app->pane->count;
  v.pending_n = app->pane->pending_n;
  v.lv = &app->pane->lv;
  v.title = app->pane->title;
  v.thread = app->pane->thread;
  v.top = v.screen == LIST ? list_top(app) : HEAD;
  v.height = v.screen == LIST ? list_height(app) : area_height(app);
  v.rows = row_source(app);
  return v;
}

static void draw_pane(App *app)
{
  const RFTheme *theme = app->theme;
  SDL_Rect bounds = { 0, 0, app->width, app->height };
  rf_fill(app->renderer, bounds, theme->soot);
  if (app->backdrop) (void)SDL_RenderCopy(app->renderer, app->backdrop, NULL, &bounds);
  int y = app->height - FOOT;
  rf_fill(app->renderer, (SDL_Rect){ 0, y, app->width, FOOT }, theme->dark);
  if (app->slide > 0) {
    /* Push/pop: both screens move with a gentle ease. */
    double p = 1.0 - (double)app->slide / SLIDE_FRAMES;
    int off = (int)(ease(p) * app->width);
    draw_screen(app, &app->ghost.view, -app->dir * off, -1, p, 0);
    View live = live_view(app);
    draw_screen(app, &live, app->dir * (app->width - off), (int)app->enter_t, -1.0, 1);
  } else {
    View live = live_view(app);
    int entering = app->entering && app->pane->screen == app->leaf;
    draw_screen(app, &live, 0, entering ? (int)app->enter_t : -1, -1.0, 1);
  }
  if (app->pane->screen != HOME) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    rf_list_bar(&app->pane->lv, &model, app->renderer, theme, list_top(app),
                app->width, list_height(app));
  }
  if (app->pane->stats_open) {
    rf_plate(app->renderer, (SDL_Rect){ 12, 70, app->width - 24, app->height - 140 },
             theme, RF_STATE_NORMAL);
    label(app, "SESSION STATISTICS", 28, 86, app->width - 60, 18, 1, 1, theme->brass);
    for (size_t i = 0; i < app->pane->stats_n; ++i)
      label(app, app->pane->stats_lines[i], 28, 118 + i * 26, app->width - 56, 13, 1, 0, theme->ink);
    badge(app, stats_close_box(app), "CLOSE",
          state_for(app, ELEM_STATCLOSE));
  }
  const char *status = app->pane->notice ? app->pane->notice : app->networked ?
    "NOC  /  LOCAL CACHE" : "PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
  label(app, status, 17, y + 5, app->width - 43, 11, 1, 1, theme->signal);
  if (app->fixture_write && app->pane->screen == LIST && app->pane->module == RF_FLOOR)
    badge(app, (SDL_Rect){ 17, y + 25, 125, 34 }, "New goal", RF_STATE_NORMAL);
  if (app->fixture_write && app->pane->module == RF_MESS &&
      app->pane->screen == DETAIL && !app->pane->view_root[0] &&
      !app->pane->picker_view) {
    /* While a sticker is attached the button clears it; otherwise it opens
     * the pack picker. */
    if (app->pane->artwork[0])
      badge(app, picker_open_box(app), "CLEAR",
            state_for(app, ELEM_PICKERCLEAR));
    else
      badge(app, picker_open_box(app), "PACKS",
            state_for(app, ELEM_PICKER));
  }
  if (app->pane->reply_open && app->pane->screen == DETAIL) {
    rf_plate(app->renderer, reply_plate(), theme, RF_STATE_NORMAL);
    label(app, "QUOTED MESSAGE", 28, 86, 300, 18, 1, 1, theme->brass);
    label(app, app->pane->reply_author, 28, 116, 304, 13, 1, 1, theme->signal);
    label(app, app->pane->reply_body, 28, 142, 304, 14, 6, 0, theme->ink);
    badge(app, reply_close_box(), "CLOSE", state_for(app, ELEM_REPLYCLOSE));
    /* Thread-browsing entry point: offered only when the quoted root has
     * committed thread replies (bounded, immediate count from SQLite). */
    long replies = reply_thread_count(app);
    if (replies > 0) {
      char affordance[32];
      (void)snprintf(affordance, sizeof affordance, "REPLIES %ld", replies);
      badge(app, reply_thread_box(), affordance,
            state_for(app, ELEM_THREADOPEN));
    }
  }
  if (app->pane->picker_view) {
    rf_plate(app->renderer, picker_plate(app), theme, RF_STATE_NORMAL);
    int cap = picker_row_cap(app);
    if (app->pane->picker_view == 1) {
      label(app, "LINE PACKS", 28, 76, 300, 18, 1, 1, theme->brass);
      size_t n = app->pane->picker_packs_n < (size_t)cap
        ? app->pane->picker_packs_n : (size_t)cap;
      if (!n)
        label(app, app->pane->picker_pack_total ? "Loading packs…"
                                          : "No packs available",
              28, PICKER_TOP, 304, 14, 1, 0, theme->dim);
      for (size_t i = 0; i < n; ++i) {
        const RFPack *pack = &app->pane->picker_packs[i];
        char line[RF_TITLE_SIZE + 32];
        (void)snprintf(line, sizeof line, "%s%s", pack->name,
                       pack->imported ? "" : "  · not imported");
        label(app, line, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 3, 296, 14,
              1, 0, theme->ink);
        label(app, pack->kind, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 21,
              296, 11, 1, 0, theme->dim);
      }
      if (app->pane->picker_pack_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->pane->picker_pack_total);
        label(app, more, 28, picker_button_row(app) - 18, 300, 11, 1, 0,
              theme->dim);
      }
    } else {
      label(app, app->pane->picker_kind[0] ? app->pane->picker_kind : "ASSETS", 28, 76,
            300, 18, 1, 1, theme->brass);
      size_t n = app->pane->picker_assets_n < (size_t)cap
        ? app->pane->picker_assets_n : (size_t)cap;
      if (!n)
        label(app, app->pane->picker_asset_total ? "Loading assets…" : "No assets",
              28, PICKER_TOP, 304, 14, 1, 0, theme->dim);
      for (size_t i = 0; i < n; ++i) {
        int ty = PICKER_TOP + (int)i * PICKER_ROW_H;
        int thumb = -1;
        char event[RF_PACK_MEDIA_EVENT_SIZE];
        /* Only ready-state textures render: the key is the same one the
         * worker reap stored (parts.h media-key layout, pack event). */
        if (rf_pack_media_event_of(event, sizeof event, app->pane->picker_pack,
                                   app->pane->picker_assets[i].id) == 0) {
          char key[MEDIA_KEY_SIZE];
          (void)rf_media_key_of(key, sizeof key, app->pane->thread, event, 0);
          for (int c = 0; c < PICKER_MEDIA_CACHE; ++c)
            if (app->picker_tex[c] && !strcmp(app->picker_key[c], key)) {
              thumb = c;
              break;
            }
        }
        if (thumb >= 0) {
          /* 32px slot, aspect-fit, vertically centered in the row. */
          int tw = app->picker_w[thumb] * 32 /
                   (app->picker_h[thumb] ? app->picker_h[thumb] : 1);
          int th = 32;
          if (tw > 32) {
            tw = 32;
            th = app->picker_h[thumb] * 32 /
                 (app->picker_w[thumb] ? app->picker_w[thumb] : 1);
          }
          if (tw < 8) tw = 8;
          if (th < 8) th = 8;
          SDL_Rect dst = { 32, ty + 4 + (32 - th) / 2, tw, th };
          SDL_RenderCopy(app->renderer, app->picker_tex[thumb], NULL, &dst);
        }
        label(app, app->pane->picker_assets[i].name, thumb >= 0 ? 72 : 32, ty + 11,
              thumb >= 0 ? 256 : 296, 14, 1, 0, theme->ink);
      }
      if (app->pane->picker_asset_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->pane->picker_asset_total);
        label(app, more, 28, picker_button_row(app) - 18, 300, 11, 1, 0,
              theme->dim);
      }
      if (!picker_pack_imported(app))
        badge(app, picker_import_box(app), "IMPORT",
              state_for(app, ELEM_PICKERIMPORT));
      badge(app, picker_back_box(app), "BACK", state_for(app, ELEM_PICKERBACK));
    }
    badge(app, picker_close_box(app), "CLOSE", state_for(app, ELEM_PICKERCLOSE));
  }
  draw_feedback(app);
  if (app->multi)
    rf_fill(app->renderer, (SDL_Rect){ app->width - 1, 0, 1, app->height }, theme->edge);
}

static void draw(App *app)
{
  ++app->frame;
  app->bake_budget = 8;
  app->next_frame = 0;
  if (app->multi) {
    SDL_Rect surface = { 0, 0, app->viewport_w, app->height };
    rf_fill(app->renderer, surface, app->theme->soot);
    for (int i = HOME; i <= (int)app->leaf; ++i) {
      SDL_Rect bounds = { pane_x(app, (Screen)i), 0, app->width, app->height };
      if (bounds.x >= app->viewport_w || bounds.x + bounds.w <= 0) continue;
      app->pane = &app->panes[i];
      (void)SDL_RenderSetViewport(app->renderer, &bounds);
      draw_pane(app);
    }
    (void)SDL_RenderSetViewport(app->renderer, &surface);
    int content = strip_width(app);
    if (content > app->viewport_w) {
      int thumb_x = (int)((double)app->offset * app->viewport_w / content);
      int thumb_w = (int)((double)app->viewport_w * app->viewport_w / content);
      rf_fill(app->renderer, (SDL_Rect){ 0, app->height - 4, app->viewport_w, 4 }, app->theme->plate);
      rf_fill(app->renderer, (SDL_Rect){ thumb_x, app->height - 4, thumb_w, 4 }, app->theme->edge);
    }
    app->pane = &app->panes[app->leaf];
  } else {
    draw_pane(app);
  }
  app->dirty = app->next_frame;
}

static int compose_ready(const App *app)
{
  /* Ready when there is sendable content: non-whitespace draft text, a
   * selected sticker (sent alone with an empty draft), or inline-emoji
   * placeholders. The IME composition must be settled. */
  return app->pane->screen == DETAIL && !app->pane->view_root[0] &&
    (!app->networked || app->pane->can_queue) &&
    !app->pane->composition[0] &&
    (app->pane->artwork[0] || app->pane->emoji_n ||
     app->pane->draft[strspn(app->pane->draft, " \t\r\n")] != '\0');
}

/* The durable queue is the only boundary that can consume a draft. */
static int queue_draft(App *app)
{
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    if (!app->fixture_write) return 0;
    if (app->pane->module == RF_FLOOR && app->pane->session_detail) {
      RFNocCompose action = app->pane->steer ? RF_NOC_STEER :
        app->pane->session_managed ? RF_NOC_REPLY : RF_NOC_PROMPT;
      return rf_noc_queue_floor_action(&app->store, action, app->pane->thread,
                                       app->pane->request_id, app->pane->agent_id, app->pane->draft);
    }
    char text[RF_TEXT_SIZE], artwork[RF_ART_SIZE];
    rf_compose_send(app, text, sizeof text, artwork, sizeof artwork);
    return rf_noc_queue(&app->store, app->pane->module, app->pane->thread, text, artwork);
  }
#endif
  RFSend send = { .module = app->pane->module, .created = (int64_t)time(NULL) };
  unsigned int nonce[4];
  sqlite3_randomness((int)sizeof nonce, nonce);
  (void)snprintf(send.operation, sizeof send.operation,
                 "preview-%08x%08x%08x%08x", nonce[0], nonce[1], nonce[2], nonce[3]);
  (void)snprintf(send.thread, sizeof send.thread, "%s", app->pane->thread);
  (void)snprintf(send.text, sizeof send.text, "%s", app->pane->draft);
  return rf_store_send(&app->store, &send) == SQLITE_OK;
}

/* Bounded pools for the session model rebuild; the model lives in App and
 * is only rebuilt when the NOC revision or a query control changes. */
static RFSession sess_pool[RF_MODEL_UNITS];
static RFRequest req_pool[64];

static void sessions_rebuild(App *app)
{
  size_t ns = 0, nr = 0;
  (void)rf_store_sessions_all(&app->store, sess_pool, RF_MODEL_UNITS, &ns);
  (void)rf_store_requests_all(&app->store, req_pool, 64, &nr);
  app->pane->q.search = app->pane->search;
  int rc = rf_session_build(sess_pool, ns, req_pool, nr, &app->pane->q, &app->pane->smodel);
  if (rc == SQLITE_OK) app->pane->count = (long)app->pane->smodel.count;
  else {
    app->pane->count = 0;
    app->pane->notice = "Session projection too large";
  }
  app->pane->win_first = -1;
  app->pane->win_n = 0;
}

static void refresh_list(App *app)
{
  long count = 0;
  if (sessions_mode(app)) {
    sessions_rebuild(app);
  } else {
    if (service_filter_on(app)) {
      char pref[RF_SMALL_SIZE] = "";
      if (rf_store_pref_get(&app->store, SERVICE_PREF, pref, sizeof pref) == SQLITE_OK)
        (void)snprintf(app->pane->service, sizeof app->pane->service, "%s", pref);
    }
    if (rf_store_thread_count_service(&app->store, app->pane->module,
                                      app->pane->service[0] ? app->pane->service : NULL,
                                      &count) == SQLITE_OK)
      app->pane->count = count;
    else {
      app->pane->count = 0;
      app->pane->notice = "Local database error";
    }
  }
  app->pane->win_first = -1;
  app->pane->win_n = 0;
  app->dirty = 1;
}

static void select_screen(App *app)
{
  const Pane *pane = app->pane;
#ifdef RF_NOC_CLIENT
  RFModule module = pane->screen == HOME ? app->panes[LIST].module : pane->module;
  rf_noc_worker_select(app->noc, module, pane->screen == DETAIL ? pane->thread : "");
#endif
  SDL_SetWindowTitle(app->window, pane->screen == DETAIL ? pane->title :
                     pane->screen == LIST ? module_name(pane->module) : "refAInery / Foundry");
}

static void refresh_detail(App *app)
{
#ifdef RF_NOC_CLIENT
  app->pane->can_queue = app->fixture_write && rf_noc_can_queue(&app->store, app->pane->module, app->pane->thread);
#endif
  long count = 0;
  /* Thread browsing counts the committed replies under view_root; the
   * conversation keeps the entries count. Both are immediate reads. */
  int ok = app->pane->view_root[0] ?
    rf_store_thread_reply_count(&app->store, app->pane->module, app->pane->thread,
                                app->pane->view_root, &count) :
    rf_store_entry_count(&app->store, app->pane->module, app->pane->thread, &count);
  if (ok == SQLITE_OK)
    app->pane->count = count;
  else {
    app->pane->count = 0;
    app->pane->notice = "Local database error";
  }
  size_t n = 0;
  if (app->pane->view_root[0]) {
    n = 0; /* Thread browsing shows replies only; the outbox stays hidden. */
  } else if (rf_store_outbox(&app->store, app->pane->module, app->pane->thread,
                             app->pane->win_pending, OUTBOX_MAX, &n) != SQLITE_OK) {
    n = 0;
  }
  app->pane->pending_n = n;
  app->pane->win_first = -1;
  app->pane->win_n = 0;
  app->dirty = 1;
}

/* Per-chat drafts: the composer buffer is the only in-memory draft state;
 * the store keeps it per (module,thread) so drafts survive navigation and
 * restarts. go() clears the buffer on every transition, so the load happens
 * here, right after the destination conversation has been selected. */
static void draft_load(App *app)
{
  app->pane->draft[0] = '\0';
  (void)rf_store_draft_get(&app->store, app->pane->module, app->pane->thread,
                           app->pane->draft, sizeof app->pane->draft);
}

/* Persist the current draft whenever the composer closes or the conversation
 * changes: navigation back, backgrounding and quit all funnel through here.
 * An empty buffer clears the row so a stale draft never reappears. */
static void draft_flush(App *app)
{
  if (app->pane->screen != DETAIL) return;
  if (app->pane->draft[0])
    (void)rf_store_draft_set(&app->store, app->pane->module, app->pane->thread, app->pane->draft);
  else
    (void)rf_store_draft_clear(&app->store, app->pane->module, app->pane->thread);
}

static void open_detail(App *app)
{
  select_screen(app);
  draft_load(app);
  refresh_detail(app);
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->pane->lv, &model, area_height(app), INT_MAX);
}

/* Thread browsing: swap the detail list to the committed replies under the
 * root revealed by the reply inspector. The count and the window are small
 * index-local reads of committed SQLite state; the render loop never
 * fetches, parses or decodes thread relations itself. */
static void open_thread(App *app)
{
  (void)snprintf(app->pane->view_root, sizeof app->pane->view_root, "%s", app->pane->reply_root);
  app->pane->reply_open = 0;
  refresh_detail(app);
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->pane->lv, &model, area_height(app), INT_MAX);
  app->dirty = 1;
}

static void ghost_clear(Ghost *g)
{
  g->view = (View){ 0 }; /* Storage is reused; the next capture overwrites its slice. */
}

/* A compact transition owns a bounded snapshot, never a live row pointer. */
static void freeze_outgoing(App *app)
{
  Ghost *g = &app->ghost;
  g->view = live_view(app);
  RFRange visible = rf_visible((int)app->pane->lv.pos, g->view.height, row_height(app), total_rows(app));
  RFRange span = rf_rows_span(g->view.rows.kind, (size_t)g->view.count, visible);
  g->view.rows = rf_rows_freeze(&g->rows, g->view.rows, span);
  (void)snprintf(g->title, sizeof g->title, "%s", app->pane->title);
  (void)snprintf(g->thread, sizeof g->thread, "%s", app->pane->thread);
  g->view.title = g->title;
  g->view.thread = g->thread;
  g->view.lv = &g->lv;
  g->lv = app->pane->lv;
  g->lv.velocity = 0;
  g->lv.fling = 0;
  g->lv.bar = 0;
}

/* A push from an ancestor replaces its descendants; a pop keeps the parent. */
static void go(App *app, Screen next)
{
  if (app->leaf == DETAIL) {
    Pane *active = app->pane;
    app->pane = &app->panes[DETAIL];
    draft_flush(app);
    app->pane = active;
  }
  Pane *origin = app->pane;
  int push = next > origin->screen;
  boot("nav: %d->%d dir=%d\n", origin->screen, next, push ? 1 : -1);
  if (!app->multi) freeze_outgoing(app);
  stop_text(app);
  origin->hover = origin->pressed = ELEM_NONE;
  app->hovered = NULL;
  app->leaf = next;
  app->pane = &app->panes[next];
  if (push) {
    memset(app->pane, 0, sizeof *app->pane);
    app->pane->screen = next;
    app->pane->module = origin->module;
  }
  reveal_leaf(app);
  app->dir = push ? 1 : -1;
  app->slide = app->multi ? 0 : SLIDE_FRAMES;
  app->enter_t = 0;
  app->enter_started = SDL_GetTicks();
  app->entering = 1;
  app->dirty = 1;
}

static int reveal_existing(App *app, Screen screen, RFModule module, const char *thread)
{
  Pane *pane = &app->panes[screen];
  if (app->leaf < screen || pane->module != module || (thread && strcmp(pane->thread, thread)))
    return 0;
  reveal_leaf(app);
  return 1;
}

/* Reply inspector: project the quoted root body the same way a row body is
 * projected — the committed flat part stream decodes linearly, no JSON. */
static void reply_project(const RFEntry *item, char *out, size_t cap)
{
  char body[RF_TEXT_SIZE];
  if (item->redacted) {
    (void)snprintf(out, cap, "[Message redacted]");
    return;
  }
  if (item->parts[0]) {
    BodyOut bo = { body, sizeof body, 0 };
    body[0] = 0;
    (void)rf_parts_walk(item->parts, body_part, &bo);
  } else {
    (void)snprintf(body, sizeof body, "%s", item->text);
  }
  (void)snprintf(out, cap, "%s", body);
}

/* A tap on a detail row carrying the "· reply" marker resolves the quoted
 * root from committed state only — one index-local primary-key read — and
 * reveals it in an overlay. Nothing here touches the network. */
static void reply_tap(App *app, long row)
{
  long d = app->pane->count - 1 - row;
  long idx = d - app->pane->win_first;
  if (idx < 0 || idx >= app->pane->win_n) return;
  const RFEntry *item = &app->pane->win_entries[idx];
  if (!item->reply_to[0]) return;
  int found = 0;
  RFEntry root;
  if (rf_store_entry_get(&app->store, app->pane->module, app->pane->thread,
                         item->reply_to, &found, &root) != SQLITE_OK) {
    app->pane->notice = "Local database error";
  } else if (!found) {
    app->pane->notice = "Original message unavailable";
  } else {
    (void)snprintf(app->pane->reply_author, sizeof app->pane->reply_author, "%s",
                   root.author);
    (void)snprintf(app->pane->reply_root, sizeof app->pane->reply_root, "%s",
                   item->reply_to);
    reply_project(&root, app->pane->reply_body, sizeof app->pane->reply_body);
    app->pane->reply_open = 1;
  }
  app->dirty = 1;
}

static void click(App *app, int x, int y)
{
  if (app->pane->stats_open) {
    if (inside(stats_close_box(app), x, y)) {
      app->pane->stats_open = 0;
      app->dirty = 1;
    }
    return;
  }
  if (app->pane->reply_open) {
    if (inside(reply_close_box(), x, y)) {
      app->pane->reply_open = 0;
      app->dirty = 1;
    } else if (reply_thread_count(app) > 0 &&
               inside(reply_thread_box(), x, y)) {
      open_thread(app);
    }
    return;
  }
  if (app->pane->picker_view) {
    if (inside(picker_close_box(app), x, y)) { picker_close(app); return; }
    if (app->pane->picker_view == 2) {
      if (inside(picker_back_box(app), x, y)) {
        app->pane->picker_view = 1;
        picker_refresh(app);
        app->dirty = 1;
        return;
      }
      if (!picker_pack_imported(app) && inside(picker_import_box(app), x, y)) {
        picker_fetch(app, "import-pack", app->pane->thread, app->pane->picker_pack);
        app->dirty = 1;
        return;
      }
      int cap = picker_row_cap(app);
      size_t n = app->pane->picker_assets_n < (size_t)cap
        ? app->pane->picker_assets_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) { picker_attach(app, (size_t)i); return; }
    } else {
      int cap = picker_row_cap(app);
      size_t n = app->pane->picker_packs_n < (size_t)cap
        ? app->pane->picker_packs_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) { picker_select_pack(app, (size_t)i); return; }
    }
    return;
  }
  if (app->pane->screen == HOME) {
    if (inside(finish_box(app), x, y)) {
      app->theme = app->theme == &rf_foundry ? &rf_blueprint : &rf_foundry;
      destroy_texture(app->backdrop);
      app->backdrop = rf_backdrop(app->renderer, WIDTH, HEIGHT, app->theme);
      if (app->animate_feedback) {
        app->fade = FADE_FRAMES;
        app->fade_started = SDL_GetTicks();
      }
      app->dirty = 1;
      return;
    }
    for (int i = 0; i < 2; ++i) {
      if (!inside(card_box(app, i), x, y)) continue;
      RFModule module = i ? RF_FLOOR : RF_MESS;
      if (reveal_existing(app, LIST, module, NULL)) return;
      go(app, LIST);
      app->pane->module = module;
      select_screen(app);
      refresh_list(app);
      return;
    }
    return;
  }
  if (inside(back_box(), x, y)) {
    Screen last = app->pane->screen;
    if (last == DETAIL && app->pane->view_root[0]) {
      /* Leave thread browsing for the conversation history. */
      app->pane->view_root[0] = '\0';
      refresh_detail(app);
      RowCtx rc = { .app = app };
      RFListModel model = make_model(&rc);
      rf_list_scroll_to(&app->pane->lv, &model, area_height(app), INT_MAX);
      return;
    }
    go(app, last == LIST ? HOME : LIST);
    select_screen(app);
    return;
  }
  if (app->pane->screen == DETAIL) {
    int tool = tools_hit(app, x, y);
    if (tool != ELEM_NONE) {
      tool_action(app, tool - ELEM_TOOL0);
      return;
    }
    if (app->pane->view_root[0] && y >= app->height - FOOT) return;
    if (app->fixture_write && app->pane->module == RF_MESS &&
        inside(picker_open_box(app), x, y)) {
      if (app->pane->artwork[0]) {        /* the button clears the sticker first */
        app->pane->artwork[0] = '\0';
        app->pane->notice = "Sticker cleared";
      } else {
        picker_open(app);
      }
      app->dirty = 1;
      return;
    }
    if ((!app->networked || app->pane->can_queue || tools_visible(app)) &&
        inside(composer_box(app), x, y)) {
      start_text(app, composer_box(app));
      app->pane->writing = 1;
    } else if (inside(queue_box(app), x, y) && compose_ready(app)) {
      if (queue_draft(app)) {
        app->pane->notice = NULL;
        stop_text(app);
        app->pane->writing = 0;
        size_t n = 0;
        (void)rf_store_outbox(&app->store, app->pane->module, app->pane->thread,
                              app->pane->win_pending, OUTBOX_MAX, &n);
        app->pane->pending_n = n;
        app->pane->draft[0] = '\0';
        app->pane->composition[0] = '\0';
        app->pane->artwork[0] = '\0';
        app->pane->emoji_n = 0;
        /* Send handoff: the durable outbox owns the text now, so the
         * conversation's draft is cleared with it. */
        (void)rf_store_draft_clear(&app->store, app->pane->module, app->pane->thread);
      } else {
        app->pane->notice = "Could not queue locally";
      }
      app->dirty = 1;
    }
    /* Tapping a "· reply" row opens the reply inspector; other detail
     * rows keep the previous no-op. */
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->pane->lv, &model, list_top(app), y, list_height(app));
    if (i >= 0) {
      /* Retry affordance on a FAILED outbox entry: the tap only flips the
       * guarded store transition FAILED -> UNKNOWN on the same persisted
       * row. The worker's existing dispatch machinery then runs the SPEC
       * status lookup and re-dispatches the SAME operationId and payload
       * only if the lookup says it never landed; the UI thread performs no
       * network I/O and never creates a second operation. */
      if (app->fixture_write && app->pane->module == RF_MESS && (long)i >= app->pane->count) {
        long q = (long)i - app->pane->count;
        if (q >= 0 && (size_t)q < app->pane->pending_n) {
          const RFSend *item = &app->pane->win_pending[app->pane->pending_n - (size_t)q - 1];
          if (item->status == RF_FAILED) {
            if (rf_store_send_state(&app->store, item->operation,
                                    RF_FAILED, RF_UNKNOWN) == SQLITE_OK) {
              size_t n = 0;
              (void)rf_store_outbox(&app->store, app->pane->module, app->pane->thread,
                                    app->pane->win_pending, OUTBOX_MAX, &n);
              app->pane->pending_n = n;
              app->pane->notice = "Retry queued; status lookup first";
            } else {
              app->pane->notice = "Could not retry send";
            }
            app->dirty = 1;
          }
          return;
        }
      }
      reply_tap(app, i);
    }
    return;
  }
  if (sessions_mode(app)) {
    for (int i = 0; i < 4; ++i) {
      if (!inside(chip_box(app, i), x, y)) continue;
      if (i == 0) app->pane->q.scope = app->pane->q.scope == RF_SCOPE_MANAGED ?
        RF_SCOPE_PI : RF_SCOPE_MANAGED;
      else if (i == 1) app->pane->q.sort = app->pane->q.sort == RF_SORT_SUBMITTED ?
        RF_SORT_UPDATED : RF_SORT_SUBMITTED;
      else if (i == 2) app->pane->q.unread = !app->pane->q.unread;
      else {
        app->pane->search_on = !app->pane->search_on;
        if (app->pane->search_on) start_text(app, search_box(app));
        else if (app->text_pane == app->pane) stop_text(app);
      }
      sessions_rebuild(app);
      app->dirty = 1;
      return;
    }
    if (app->pane->search_on && inside(search_box(app), x, y)) {
      start_text(app, search_box(app));
      return;
    }
  }
  if (app->fixture_write && app->pane->module == RF_FLOOR &&
      inside((SDL_Rect){ 17, app->height - FOOT + 25, 125, 34 }, x, y)) {
    if (reveal_existing(app, DETAIL, RF_FLOOR, "")) return;
    go(app, DETAIL);
    snprintf(app->pane->title, sizeof app->pane->title, "New FLOOR goal");
    open_detail(app);
    return;
  }
  if (service_filter_on(app)) {
    for (int i = 0; i < 4; ++i) {
      if (!inside(chip_box(app, i), x, y)) continue;
      (void)snprintf(app->pane->service, sizeof app->pane->service, "%s", service_values[i]);
      (void)rf_store_pref_set(&app->store, SERVICE_PREF, app->pane->service);
      refresh_list(app);
      rf_list_reset(&app->pane->lv);
      app->dirty = 1;
      return;
    }
  }
  if (app->pane->count > 0 && y >= list_top(app) &&
      y < list_top(app) + list_height(app) && x >= 16 && x < app->width - 16) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->pane->lv, &model, list_top(app), y,
                           list_height(app));
    if (i < 0) return;
    if (sessions_mode(app)) {
      if (i < 0 || (size_t)i >= app->pane->smodel.count) return;
      const RFUnit *u = &app->pane->smodel.units[i];
      const char *thread = u->session_key[0] ? u->session_key : u->key;
      if (reveal_existing(app, DETAIL, app->pane->module, thread)) return;
      go(app, DETAIL);
      (void)snprintf(app->pane->thread, sizeof app->pane->thread, "%s", thread);
      (void)snprintf(app->pane->title, sizeof app->pane->title, "%s", u->title);
      app->pane->session_detail = 1;
      app->pane->session_managed = u->managed && u->has_request;
      (void)snprintf(app->pane->request_id, sizeof app->pane->request_id, "%s",
                     app->pane->session_managed ? u->key : "");
      (void)snprintf(app->pane->agent_id, sizeof app->pane->agent_id, "%s", u->agent);
      app->pane->can_cancel = rf_session_cancellable_status(u->status, u->cancel);
      app->pane->can_wrap = rf_session_wrapup_status(u->status);
      app->pane->steer = 0;
      open_detail(app);
      return;
    }
    prepare_rows(app);
    int idx = rf_rows_slot(row_source(app), i);
    if (idx < 0) return;
    const RFThread *row = &app->pane->win_threads[idx];
    if (reveal_existing(app, DETAIL, app->pane->module, row->id)) return;
    go(app, DETAIL);
    (void)snprintf(app->pane->thread, sizeof app->pane->thread, "%s", row->id);
    (void)snprintf(app->pane->title, sizeof app->pane->title, "%s", row->title);
    open_detail(app);
  }
}

static void pointer(App *app, int event, int x, int y, int mouse)
{
  boot("ptr: ev=%d x=%d y=%d mouse=%d\n", event, x, y, mouse);
  if (event == 0) {
    app->pane->down = 1;
    app->pane->dragged = 0;
    app->pane->y_down = y;
    app->pane->y_last = y;
    rf_list_press(&app->pane->lv, app->pane->lv.pos, SDL_GetTicks());
    int id = hit(app, x, y);
    if (id != app->pane->pressed) {
      app->pane->pressed = id;
      app->dirty = 1;
    }
  } else if (event == 1) {
    if (app->pane->down && app->pane->screen != HOME &&
        app->pane->y_down >= list_top(app) && app->pane->y_down < app->height - FOOT) {
      if (!app->pane->dragged && abs(y - app->pane->y_down) > 5) {
        app->pane->dragged = 1;
        if (app->pane->pressed != ELEM_NONE) {
          app->pane->pressed = ELEM_NONE;
          app->dirty = 1;
        }
      }
      if (app->pane->dragged) {
        RowCtx rc = { .app = app };
        RFListModel model = make_model(&rc);
        rf_list_move(&app->pane->lv, app->pane->y_last - y, &model,
                     list_height(app), SDL_GetTicks());
        app->dirty = 1;
      }
      app->pane->y_last = y;
    } else if (!app->pane->down && mouse) {
      int id = hit(app, x, y);
      if (id != app->pane->hover) {
        app->pane->hover = id;
        app->dirty = 1;
      }
    }
  } else if (event == 2 && app->pane->down) {
    app->pane->down = 0;
    int id = hit(app, x, y);
    if (!app->pane->dragged) {
      int activate = id == app->pane->pressed;
      if (app->animate_feedback && id != ELEM_NONE && activate) {
        app->pane->pop_id = id;
        app->pane->pop_age = 0;
        app->pane->pop_started = SDL_GetTicks();
      }
      app->pane->pressed = ELEM_NONE;
      app->pane->hover = mouse ? id : ELEM_NONE;
      app->dirty = 1;
      if (activate) click(app, x, y);
    } else {
      /* Release: hand the position to the physics loop as a fling, or let
       * the spring pull an overscrolled list back to its ends. */
      RowCtx rc = { .app = app };
      RFListModel model = make_model(&rc);
      rf_list_release(&app->pane->lv, &model, list_height(app));
      app->pane->tick_last = SDL_GetTicks();
      if (app->pane->pressed != ELEM_NONE) {
        app->pane->pressed = ELEM_NONE;
        app->dirty = 1;
      }
    }
  }
}

static void clear_hover(App *app)
{
  if (app->hovered && app->hovered->hover != ELEM_NONE) {
    app->hovered->hover = ELEM_NONE;
    app->dirty = 1;
  }
  app->hovered = NULL;
}

static void cancel_pointer(App *app)
{
  if (app->captured) {
    app->captured->down = 0;
    app->captured->pressed = ELEM_NONE;
    app->captured = NULL;
    app->dirty = 1;
  }
  app->gesture = 0;
}

/* Lock the axis once past slop. A vertical drag stays with its original pane
 * even if the pointer crosses a boundary; a horizontal drag never clicks. */
static void route_pointer(App *app, int event, int x, int y, int mouse)
{
  if (mouse) app->mouse_x = x;
  if (event == 0 && app->captured) return;
  Pane *target = event == 0 || (!app->captured && event == 1)
    ? pane_at(app, x) : app->captured;
  if (mouse && (event == 0 || (!app->captured && event == 1))) {
    if (target != app->hovered) clear_hover(app);
    app->hovered = target;
  }
  if (!target) return;
  app->pane = target;
  int local_x = x - pane_x(app, target->screen);
  if (event == 0) {
    app->captured = target;
    app->down_x = x;
    app->down_offset = app->offset;
    app->gesture = 0;
    pointer(app, event, local_x, y, mouse);
  } else if (app->captured) {
    int dx = x - app->down_x, dy = y - target->y_down;
    if (!app->gesture && (abs(dx) > 5 || abs(dy) > 5))
      app->gesture = abs(dx) > abs(dy) ? 1 : -1;
    if (app->gesture == 1) {
      target->pressed = ELEM_NONE;
      if (app->multi) pan_to(app, app->down_offset - dx);
      if (event == 2) cancel_pointer(app);
      app->dirty = 1;
    } else if (event == 2) {
      app->captured = NULL;
      if (target->dragged || (!app->gesture && pane_at(app, x) == target))
        pointer(app, event, local_x, y, mouse);
      else {
        target->down = 0;
        target->pressed = ELEM_NONE;
        app->dirty = 1;
      }
    } else {
      pointer(app, event, local_x, y, mouse);
    }
  } else {
    pointer(app, event, local_x, y, mouse);
  }
  app->pane = &app->panes[app->leaf];
}

static void wheel_at(App *app, int x, int horizontal, int vertical)
{
  if (horizontal && app->multi) {
    clear_hover(app);
    pan_to(app, app->offset - horizontal * 48);
  }
  if (!vertical) return;
  Pane *target = pane_at(app, x);
  if (!target || target->screen == HOME) return;
  app->pane = target;
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&target->lv, &model, list_height(app), target->lv.pos - (double)vertical * 48);
  app->dirty = 1;
  app->pane = &app->panes[app->leaf];
}

static void layout(App *app, SDL_Window *window)
{
  int w = 0, h = 0;
  SDL_GetWindowSize(window, &w, &h);
  if (w <= 0 || h <= 0) return;
  /* Scale down only when the window is smaller than the basic controls. */
  int shorter = w < h ? w : h;
  double scale = shorter < 320 ? 320.0 / shorter : 1.0;
  int width = (int)(w * scale + 0.5), height = (int)(h * scale + 0.5);
  int multi = w >= 2 * MIN_PANE;
  if (width == app->viewport_w && height == app->height && multi == app->multi) return;
  cancel_pointer(app);
  clear_hover(app);
  int old_height = app->height;
  app->multi = multi;
  app->viewport_w = width;
  app->width = multi ? width / 2 : width;
  if (multi && app->width > MAX_PANE) app->width = MAX_PANE;
  (void)SDL_RenderSetLogicalSize(app->renderer, width, height);
  app->slide = 0;
  ghost_clear(&app->ghost);
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    app->pane = &app->panes[i];
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    app->height = old_height;
    int at_bottom = i == DETAIL &&
      app->pane->lv.pos >= rf_list_max(&app->pane->lv, &model, list_height(app)) - 2;
    app->height = height;
    if (old_height != height)
      rf_list_scroll_to(&app->pane->lv, &model, list_height(app), at_bottom ? INT_MAX : app->pane->lv.pos);
  }
  app->pane = &app->panes[app->leaf];
  reveal_leaf(app);
  if (app->text_pane) {
    if (!multi && app->text_pane != app->pane) stop_text(app);
    else place_text_input(app, app->text_pane->screen == DETAIL ? composer_box(app) : search_box(app));
  }
  app->dirty = 1;
}

static int input(App *app, SDL_Window *window, const SDL_Event *event)
{
  if (app->text_pane && (event->type == SDL_TEXTINPUT || event->type == SDL_TEXTEDITING ||
      (event->type == SDL_KEYDOWN && event->key.keysym.sym != SDLK_ESCAPE)))
    app->pane = app->text_pane;
  switch (event->type) {
    case SDL_APP_TERMINATING:
    case SDL_QUIT: return 0;
    case SDL_APP_LOWMEMORY: release_textures(app); break;
    case SDL_APP_WILLENTERBACKGROUND: app->background = 1; draft_flush(app); break;
    case SDL_APP_DIDENTERFOREGROUND: app->background = 0; app->dirty = 1; break;
    case SDL_WINDOWEVENT:
      if (event->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) layout(app, window);
      if (event->window.event == SDL_WINDOWEVENT_EXPOSED) app->dirty = 1;
      if (event->window.event == SDL_WINDOWEVENT_LEAVE) clear_hover(app);
      if (event->window.event == SDL_WINDOWEVENT_FOCUS_LOST) cancel_pointer(app);
      break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
      if (event->button.which != SDL_TOUCH_MOUSEID && event->button.button == SDL_BUTTON_LEFT)
        route_pointer(app, event->type == SDL_MOUSEBUTTONDOWN ? 0 : 2,
                      event->button.x, event->button.y, 1);
      break;
    case SDL_MOUSEMOTION:
      if (event->motion.which != SDL_TOUCH_MOUSEID)
        route_pointer(app, 1, event->motion.x, event->motion.y, 1);
      break;
    case SDL_FINGERDOWN:
      if (!app->finger_active) {
        app->finger = event->tfinger.fingerId;
        app->finger_active = 1;
        route_pointer(app, 0, (int)(event->tfinger.x * app->viewport_w),
                      (int)(event->tfinger.y * app->height), 0);
      }
      break;
    case SDL_FINGERMOTION:
    case SDL_FINGERUP:
      if (app->finger_active && event->tfinger.fingerId == app->finger) {
        route_pointer(app, event->type == SDL_FINGERUP ? 2 : 1,
                      (int)(event->tfinger.x * app->viewport_w), (int)(event->tfinger.y * app->height), 0);
        if (event->type == SDL_FINGERUP) app->finger_active = 0;
      }
      break;
    case SDL_MOUSEWHEEL:
      if (app->multi && (SDL_GetModState() & KMOD_SHIFT))
        wheel_at(app, app->mouse_x, event->wheel.x ? event->wheel.x : event->wheel.y, 0);
      else
        wheel_at(app, app->mouse_x, event->wheel.x, event->wheel.y);
      break;
    case SDL_TEXTINPUT:
      if (sessions_mode(app) && app->pane->search_on) {
        size_t length = strlen(app->pane->search);
        size_t extra = strlen(event->text.text);
        if (length + extra < RF_SMALL_SIZE) {
          memcpy(app->pane->search + length, event->text.text, extra + 1);
          sessions_rebuild(app);
          app->dirty = 1;
        }
        break;
      }
      if (app->pane->writing && app->pane->screen == DETAIL) {
        size_t length = strlen(app->pane->draft);
        size_t extra = strlen(event->text.text);
        if (length + extra <= TEXT_LIMIT) {
          memcpy(app->pane->draft + length, event->text.text, extra + 1);
          app->pane->composition[0] = '\0';
          app->dirty = 1;
        }
      }
      break;
    case SDL_TEXTEDITING:
      if (app->pane->writing) {
        (void)snprintf(app->pane->composition, sizeof app->pane->composition, "%s", event->edit.text);
        app->dirty = 1;
      }
      break;
    case SDL_KEYDOWN:
      if (event->key.keysym.sym == SDLK_ESCAPE && app->pane->screen != HOME) {
        if (app->pane->stats_open) {
          SDL_Rect close = stats_close_box(app);
          click(app, close.x + 1, close.y + 1);
        } else click(app, 30, 27);
      }
      else if (app->multi && !app->text_pane &&
               (event->key.keysym.sym == SDLK_LEFT || event->key.keysym.sym == SDLK_RIGHT)) {
        clear_hover(app);
        pan_to(app, app->offset + (event->key.keysym.sym == SDLK_LEFT ? -app->width : app->width));
      }
      else if (app->pane->screen == HOME && (event->key.keysym.sym == SDLK_1 ||
                                        event->key.keysym.sym == SDLK_2)) {
        SDL_Rect card = card_box(app, event->key.keysym.sym == SDLK_2);
        click(app, card.x + 1, card.y + 1);
      }
      else if (event->key.keysym.sym == SDLK_RETURN && app->pane->screen == LIST &&
               app->text_pane != app->pane)
        click(app, 40, list_top(app) + 12);
      else if (event->key.keysym.sym == SDLK_BACKSPACE &&
               sessions_mode(app) && app->pane->search_on) {
        size_t n = strlen(app->pane->search);
        if (n && !app->pane->composition[0]) {
          while (--n > 0 && ((unsigned char)app->pane->search[n] & 0xc0) == 0x80) {}
          app->pane->search[n] = '\0';
          sessions_rebuild(app);
          app->dirty = 1;
        }
      }
      else if (event->key.keysym.sym == SDLK_RETURN && compose_ready(app)) {
        /* Queue via the same path as the button. */
        SDL_Rect queue = queue_box(app);
        click(app, queue.x + queue.w / 2, queue.y + queue.h / 2);
      }
      else if (event->key.keysym.sym == SDLK_BACKSPACE && app->pane->writing) {
        size_t n = strlen(app->pane->draft);
        if (n && !app->pane->composition[0]) {
          while (--n > 0 && ((unsigned char)app->pane->draft[n] & 0xc0) == 0x80) {}
          app->pane->draft[n] = '\0';
          app->dirty = 1;
        }
      }
      break;
    default: break;
  }
  app->pane = &app->panes[app->leaf];
  return 1;
}

/* Retain the artwork's nominal 60 Hz phases without counting draws or pumps. */
static unsigned phase_at(Uint32 now, Uint32 start, unsigned limit)
{
  Uint32 elapsed = now - start;
  return elapsed >= (limit * 1000 + 59) / 60 ? limit : elapsed * 60 / 1000;
}

static void advance_effects(App *app, Uint32 now)
{
  if (app->entering) {
    unsigned age = phase_at(now, app->enter_started, ENTER_MAX);
    if (app->enter_t != age) app->dirty = 1;
    app->enter_t = age;
    if (app->slide) {
      app->slide = age < SLIDE_FRAMES ? SLIDE_FRAMES - (int)age : 0;
      if (!app->slide) ghost_clear(&app->ghost);
    }
    if (age == ENTER_MAX) app->entering = 0;
  }
  if (app->fade) {
    int fade = FADE_FRAMES - (int)phase_at(now, app->fade_started, FADE_FRAMES);
    if (app->fade != fade) app->dirty = 1;
    app->fade = fade;
  }
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    Pane *pane = &app->panes[i];
    if (pane->pop_id != ELEM_NONE) {
      int age = (int)phase_at(now, pane->pop_started, POP_FRAMES);
      if (pane->pop_age != age) app->dirty = 1;
      pane->pop_age = age;
      if (age == POP_FRAMES) pane->pop_id = ELEM_NONE;
    }
    if (pane->cancel_armed && SDL_TICKS_PASSED(now, pane->cancel_until)) {
      pane->cancel_armed = 0;
      app->dirty = 1;
    }
  }
}

static int animating(const App *app)
{
  if (app->entering || app->fade) return 1;
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    const Pane *pane = &app->panes[i];
    if (pane->pop_id != ELEM_NONE || pane->lv.fling ||
        (pane->screen != HOME && pane->lv.bar && !pane->down)) return 1;
  }
  return 0;
}

/* Returns -1 on close, 0 if clean/hidden, or 1 if the caller should render. */
static int advance(App *app, int snapshot_chat)
{
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (!input(app, app->window, &event)) return -1;
  }
#ifdef RF_NOC_CLIENT
  if (app->networked &&
      rf_noc_worker_outcome(app->noc, app->outcome_buf, sizeof app->outcome_buf)) {
    if (!strcmp(app->outcome_buf, "STATISTICS UPDATED")) {
      app->pane->stats_n = 0;
      boot("stats: render start thread=%s\n", app->pane->thread);
      int n = rf_noc_statistics_render(&app->store, app->pane->thread,
                                       app->pane->stats_lines, 14);
      app->pane->stats_n = n > 0 ? (size_t)n : 0;
      boot("stats: render n=%zu\n", app->pane->stats_n);
      if (n > 0)
        app->pane->stats_open = 1;
      else
        app->pane->notice = "Statistics unavailable";
    } else if (!strcmp(app->outcome_buf, "PACKS UPDATED") ||
               !strcmp(app->outcome_buf, "PACK ASSETS UPDATED")) {
      /* Catalog/assets staged off-thread; the revision handler below refreshes
       * the open picker from committed state. */
    } else if (!strcmp(app->outcome_buf, "PACKS FAILED") ||
               !strcmp(app->outcome_buf, "PACK ASSETS FAILED")) {
      app->pane->notice = "Packs unavailable";
    } else if (app->pane->picker_view && !strcmp(app->outcome_buf, "ACTION ACCEPTED")) {
      app->pane->notice = "Pack imported";
    } else if (app->pane->picker_view && !strcmp(app->outcome_buf, "ACTION REJECTED")) {
      app->pane->notice = "Import not permitted";
    } else if (app->pane->picker_view &&
               !strcmp(app->outcome_buf, "ACTION OUTCOME UNKNOWN")) {
      app->pane->notice = "Import outcome unknown";
    } else {
      app->pane->notice = app->outcome_buf;
    }
    app->dirty = 1;
  }
  unsigned revision = rf_noc_worker_revision(app->noc);
  if (revision != app->noc_revision) {
    app->noc_revision = revision;
    if (app->leaf >= LIST) {
      app->pane = &app->panes[LIST];
      refresh_list(app);
      app->pane = &app->panes[app->leaf];
    }
    if (app->leaf == DETAIL) {
      RowCtx rc = { .app = app };
      RFListModel model = make_model(&rc);
      int at_bottom = app->pane->lv.pos >= rf_list_max(&app->pane->lv, &model, area_height(app)) - 2;
      refresh_detail(app);
      if (at_bottom && !app->pane->down)
        rf_list_scroll_to(&app->pane->lv, &model, area_height(app), INT_MAX);
    }
    /* Pack catalog/asset staging and the import re-fetch all bump the
     * revision; refresh the open picker from committed state here. */
    if (app->pane->picker_view) picker_refresh(app);
  }
  if (!app->background) reap_media(app);
#endif
  if (snapshot_chat && app->pane->screen == LIST && app->pane->count > 0)
    click(app, 40, list_top(app) + 20);
  unsigned now = SDL_GetTicks();
  advance_effects(app, now);
  for (int i = LIST; i <= (int)app->leaf; ++i) {
    app->pane = &app->panes[i];
    Pane *pane = app->pane;
    double dt = pane->lv.fling ? (now - pane->tick_last) / 1000.0 : 0;
    pane->tick_last = now;
    if (dt > 0.033) dt = 0.033;
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    if (rf_list_physics(&pane->lv, &model, list_height(app), dt)) app->dirty = 1;
    if (rf_list_bar_tick(&pane->lv, pane->down || pane->lv.fling, now)) app->dirty = 1;
  }
  if (app->dirty && !app->background) {
    for (int i = LIST; i <= (int)app->leaf; ++i) {
      if (i != (int)app->leaf && !app->multi) continue;
      int x = pane_x(app, (Screen)i);
      if (x + app->width <= 0 || x >= app->viewport_w) continue;
      app->pane = &app->panes[i];
      prepare_rows(app);
    }
    app->pane = &app->panes[app->leaf];
    return 1;
  }
  app->pane = &app->panes[app->leaf];
  return 0;
}

static int save_frame(App *app, const char *path);

#ifdef RF_BENCHMARK
/* One deterministic journey through the seeded 12,000-row conversation. */
static void benchmark_step(App *app, Uint32 now)
{
  RFBench *b = &app->bench;
  if (app->networked || b->step >= RF_BENCH_STEPS || !SDL_TICKS_PASSED(now, b->due)) return;
  unsigned step = b->step++;
  b->due = now + 16;
  Uint64 input_at = SDL_GetPerformanceCounter();
  int input_event = 1;
  if (step == 70) click(app, 80, 235);
  else if (step == 108) click(app, 80, list_top(app) + 20);
  else if (step == 145) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    rf_list_scroll_to(&app->pane->lv, &model, area_height(app), rf_list_max(&app->pane->lv, &model, area_height(app)) / 2);
    app->dirty = 1;
  } else if (step >= 153 && step <= 201) {
    unsigned pos = (step - 153) % 12;
    pointer(app, pos == 0 ? 0 : pos == 11 ? 2 : 1, 180, 140 + (int)pos * 28, 0);
    if (step == 201 && app->pane->down) pointer(app, 2, 180, 140, 0);
  } else if (step == 235) click(app, 35, 27);
  else input_event = 0;
  if (input_event && !b->input) b->input = input_at;
  if (step == RF_BENCH_STEPS - 1) {
    double scale = 1000.0 / SDL_GetPerformanceFrequency();
    boot("bench: end screen=%d samples=%u idle_draws=%u\n", app->pane->screen, b->n, b->idle_draws);
    for (unsigned i = 0; i < b->n; ++i) {
      const RFBenchSample *s = &b->samples[i];
      boot("bench: frame %u %.3f %.3f %.3f %.3f %u %u\n", s->step,
           s->cpu * scale, s->interval * scale, s->input * scale, s->sql * scale,
           s->fetches, s->misses);
    }
#ifndef __IPHONEOS__
    SDL_Event quit = { .type = SDL_QUIT };
    (void)SDL_PushEvent(&quit);
#endif
  }
}
#endif

/* Draw once. Snapshots read the backbuffer before SDL presents it. */
static int render_frame(App *app, const char *snapshot)
{
  draw(app);
  if (snapshot && !app->dirty && !animating(app))
    return save_frame(app, snapshot) < 0 ? -1 : 1;
#ifdef RF_BENCHMARK
  Uint64 ready = SDL_GetPerformanceCounter();
#endif
  SDL_RenderPresent(app->renderer);
#ifdef RF_BENCHMARK
  RFBench *b = &app->bench;
  if (!app->networked && b->step && b->step < RF_BENCH_STEPS && b->n < RF_BENCH_SAMPLES) {
    Uint64 presented = SDL_GetPerformanceCounter();
    b->samples[b->n++] = (RFBenchSample) { ready - b->started,
      b->last_present ? presented - b->last_present : 0, b->input ? presented - b->input : 0,
      b->sql, b->fetches, b->misses, b->step - 1 };
    if ((b->step > 48 && b->step <= 70) || b->step > 272) ++b->idle_draws;
    b->input = 0;
    b->last_present = presented;
  }
#endif
  return 0;
}

#if defined(__EMSCRIPTEN__)
static App *browser_app;
extern void rf_web_observe_viewport(void);

EMSCRIPTEN_KEEPALIVE void rf_browser_resize(int w, int h)
{
  if (!browser_app || w <= 0 || h <= 0) return;
  int old_w = 0, old_h = 0;
  SDL_GetWindowSize(browser_app->window, &old_w, &old_h);
  if (w != old_w || h != old_h) SDL_SetWindowSize(browser_app->window, w, h);
  layout(browser_app, browser_app->window);
}

static void browser_frame(void *data)
{
  App *app = data;
  int drew = advance(app, 0);
  if (drew > 0) (void)render_frame(app, NULL);
  /* No pthread join on the browser main thread. The page owns this process. */
  if (drew < 0) {
    browser_app = NULL;
    emscripten_cancel_main_loop();
  }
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

/* Breadcrumb log written next to the bundle so headless boots are
 * diagnosable; stderr keeps the same messages when a terminal exists. */
static FILE *boot_log;
static void boot(const char *fmt, ...)
{
  va_list ap;
  if (boot_log) {
    va_start(ap, fmt);
    vfprintf(boot_log, fmt, ap);
    va_end(ap);
    fflush(boot_log);
  }
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
}

static void trace_stage(const char *stage) { boot("store: %s\n", stage); }

#if defined(__IPHONEOS__)
/* SDL_GetPrefPath only computes the sandbox path; SQLite cannot create the
 * nested parents, so a fresh install would fail its first store open. */
static void ensure_dir(const char *path)
{
  char buf[2048];
  size_t n = strlen(path);
  if (n == 0 || n >= sizeof buf) return;
  memcpy(buf, path, n + 1);
  int rc;
  for (char *p = buf + 1; *p; ++p) {
    if (*p == '/') {
      *p = '\0';
      (void)mkdir(buf, 0755);
      *p = '/';
    }
  }
  rc = mkdir(buf, 0755) == 0 ? 0 : errno;
  if (rc && rc != EEXIST) {
    boot("boot: ensure-dir failed errno=%d path=%s\n", rc, path);
  }
}

#endif

int main(int argc, char **argv)
{
#if defined(__APPLE__)
  char exe[1024];
  uint32_t size = sizeof exe;
  if (_NSGetExecutablePath(exe, &size) == 0) {
    char *slash = strrchr(exe, '/');
    if (slash) {
      *slash = '\0';
      /* Rootless iOS installs keep the bundle outside any Documents tree;
       * create the parent so the breadcrumb survives both layouts. */
      char parent[1024];
      (void)snprintf(parent, sizeof parent, "%s/../Documents", exe);
      (void)mkdir(parent, 0755);
      (void)snprintf(exe, sizeof exe, "%s/../Documents/rf-boot.log", exe);
      boot_log = fopen(exe, "w");
    }
  }
  if (!boot_log) {
    const char *home = getenv("HOME");
    if (home && *home) {
      (void)snprintf(exe, sizeof exe, "%s/rf-boot.log", home);
      boot_log = fopen(exe, "w");
    }
  }
  if (!boot_log) {
    boot_log = fopen("/tmp/rf-boot.log", "w");
  }
#endif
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
  (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
  flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  boot("boot: sdl-init-ok\n");
  SDL_Window *window = SDL_CreateWindow("refAInery / Foundry", SDL_WINDOWPOS_CENTERED,
    SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, flags);
  boot("boot: window=%p\n", (void *)window);
  App *app = calloc(1, sizeof *app);
  if (app) app->pane = &app->panes[HOME];
  char *pref = NULL;
  int status = 1;
#if defined(__IPHONEOS__) || (defined(__EMSCRIPTEN__) && defined(RF_NOC_CLIENT))
  char local_path[2048];
#endif
#if defined(__EMSCRIPTEN__) && defined(RF_NOC_CLIENT)
  if (!app) goto cleanup;
  int mode = rf_noc_worker_config(&app->noc, NULL, local_path, sizeof local_path);
  if (mode < 0) { SDL_SetError("Invalid browser NOC profile"); goto cleanup; }
  app->networked = mode;
  if (mode) path = local_path;
#endif
#if defined(__IPHONEOS__)
  if (!strcmp(path, ":memory:")) {
    pref = SDL_GetPrefPath("refAInery", "FoundryPreview");
    if (!pref) goto cleanup;
#ifdef RF_NOC_CLIENT
    if (!app) goto cleanup;
    int mode = rf_noc_worker_config(&app->noc, pref, local_path, sizeof local_path);
    if (mode < 0) { SDL_SetError("Invalid native NOC profile"); goto cleanup; }
    app->networked = mode;
#endif
    if (!app || !app->networked) {
      int length = snprintf(local_path, sizeof local_path, "%sfixture.sqlite", pref);
      if (length < 0 || (size_t)length >= sizeof local_path) goto cleanup;
    }
    ensure_dir(pref);
    if (!boot_log) {
      /* Sandboxes deny the bundle-relative and /tmp fallbacks; the prefs
       * directory is the one place a sandboxed boot can always write. */
      char logpath[2048];
      (void)snprintf(logpath, sizeof logpath, "%srf-boot.log", pref);
      boot_log = fopen(logpath, "w");
    }
    path = local_path;
  }
#endif
  if (!window || !app) goto cleanup;
  app->window = window;
  app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!app->renderer) boot("boot: renderer-acc err=%s\n", SDL_GetError());
  if (!app->renderer) app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  boot("boot: renderer=%p err=%s\n", (void *)app->renderer, SDL_GetError());
  boot("boot: store-open path=%s\n", path);
  rf_store_trace = trace_stage;
  int open_rc = rf_store_open(&app->store, path);
  boot("boot: store-open-rc=%d\n", open_rc);
  if (open_rc != SQLITE_OK) goto cleanup;
  rf_store_trace = NULL;
  boot("boot: store-open-ok\n");
#ifdef RF_NOC_CLIENT
  if (app->noc) {
    if (!rf_noc_outbox_init(&app->store)) goto cleanup;
    app->fixture_write = rf_noc_worker_writable(app->noc);
    if (!rf_noc_worker_start(app->noc)) app->pane->notice = "NOC worker unavailable";
    boot("boot: worker-started\n");
  }
#endif
  if (!app->networked) (void)seed(&app->store);
  app->theme = &rf_foundry;
  app->backdrop = rf_backdrop(app->renderer, WIDTH, HEIGHT, app->theme);
  app->animate_feedback = !snapshot;
  app->enter_started = app->pane->tick_last = SDL_GetTicks();
  app->entering = 1;
  layout(app, window);
  SDL_StopTextInput();
  if (snapshot_chat) {
    SDL_Rect card = card_box(app, 0);
    click(app, card.x + 1, card.y + 1);
  }
#if defined(__EMSCRIPTEN__)
  if (!snapshot) {
    browser_app = app;
    rf_web_observe_viewport();
    emscripten_set_main_loop_arg(browser_frame, app, 0, 1);
  }
#endif
  Uint32 deadline = SDL_GetTicks() + 6000;
#ifdef RF_TRACE_FRAMES
  unsigned presents = 0;
  Uint32 idle_since = 0;
  int idle = 0;
#endif
  SDL_RendererInfo info = { 0 };
  (void)SDL_GetRendererInfo(app->renderer, &info);
  status = 0;
  for (;;) {
    Uint32 started = SDL_GetTicks();
#ifdef RF_BENCHMARK
    app->bench.started = SDL_GetPerformanceCounter();
    app->bench.sql = app->bench.fetches = app->bench.misses = 0;
    if (!snapshot && !app->background) benchmark_step(app, started);
#endif
    int redraw = advance(app, snapshot_chat);
    if (redraw < 0) break;
    if (redraw) {
#ifdef RF_TRACE_FRAMES
      if (idle) {
        boot("frames: resume after %u ms draws=%u presents=%u\n",
             (unsigned)(SDL_GetTicks() - idle_since), app->frame, presents);
        idle = 0;
      }
#endif
      const char *capture = !snapshot_chat || (app->pane->count > 0 && app->pane->screen == DETAIL)
        ? snapshot : NULL;
      int result = render_frame(app, capture);
      if (result) { status = result < 0; break; }
#ifdef RF_TRACE_FRAMES
      ++presents;
#endif
    }
    Uint32 now = SDL_GetTicks();
    if (snapshot && SDL_TICKS_PASSED(now, deadline)) { status = 1; break; }
    int wait = -1;
    if (!app->background) {
      if (app->dirty || animating(app)) {
        if (redraw && (info.flags & SDL_RENDERER_PRESENTVSYNC)) continue;
        Uint32 elapsed = now - started;
        wait = elapsed < FRAME_WAIT_MS ? FRAME_WAIT_MS - (int)elapsed : 0;
      } else if (app->pane->cancel_armed) {
        wait = SDL_TICKS_PASSED(now, app->pane->cancel_until) ? 0 : (int)(app->pane->cancel_until - now);
      }
    }
    if (snapshot && (wait < 0 || (Uint32)wait > deadline - now))
      wait = (int)(deadline - now);
#ifdef RF_BENCHMARK
    if (!snapshot && !app->networked && !app->background && app->bench.step < RF_BENCH_STEPS) {
      int until = SDL_TICKS_PASSED(now, app->bench.due) ? 0 : (int)(app->bench.due - now);
      if (wait < 0 || until < wait) wait = until;
    }
#endif
#ifdef RF_TRACE_FRAMES
    if (wait < 0 && !idle) {
      idle_since = now;
      idle = 1;
      boot("frames: idle draws=%u presents=%u\n", app->frame, presents);
    }
#endif
    /* SDL owns the platform event pump, including UIKit lifecycle events. */
    SDL_Event event;
    if (wait && SDL_WaitEventTimeout(&event, wait) && !input(app, window, &event)) break;
  }
cleanup:
  if (status) SDL_Log("preview: %s", SDL_GetError());
  if (app) {
    ghost_clear(&app->ghost);
    /* Quit is a composer close too: persist any open draft before the
     * store goes away. No-op outside DETAIL. */
    draft_flush(app);
#ifdef RF_NOC_CLIENT
    rf_noc_worker_close(app->noc);
#endif
    rf_store_close(&app->store);
    destroy_texture(app->backdrop);
    release_textures(app);
    if (app->renderer) SDL_DestroyRenderer(app->renderer);
    free(app);
  }
  if (window) SDL_DestroyWindow(window);
  SDL_free(pref);
  SDL_Quit();
  return status;
}