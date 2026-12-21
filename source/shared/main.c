#include <stdarg.h>
#include <stdio.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include "listview.h"
#include "parts.h"
#include "session_model.h"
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
#endif

#define WIDTH 360
#define HEIGHT 640
#define HEAD 110
#define FOOT 68
#define CACHE 72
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
#define WIN_ROWS 96
#define WIN_OVER 24
#define OUTBOX_MAX 8
#define CTRL_H 34
#define SRCH_H 30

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
  /* MESS list provider filter; "" shows every provider. Persisted in the
   * store prefs table so the choice survives restarts. */
  char service[RF_SMALL_SIZE];
  int steer, arm, session_detail, session_managed, can_cancel, can_wrap;
  char request_id[RF_OPERATION_SIZE];
  char agent_id[RF_SMALL_SIZE];
  char notice_buf[96];
  char outcome_buf[96];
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
  Ghost ghost;
  int slide, dir;
  unsigned enter_t;
  Ink cache[CACHE];
  /* Bounded artwork cache; decoded RGBA arrives from the NOC worker. */
  SDL_Texture *media_tex[MEDIA_CACHE];
  char media_key[MEDIA_CACHE][MEDIA_KEY_SIZE];
  int media_w[MEDIA_CACHE], media_h[MEDIA_CACHE];
  unsigned media_tick[MEDIA_CACHE];
  unsigned media_clock;
  /* Bounded LINE pack preview cache, keyed per (room, pack, asset) through
   * the same worker rings; kept in its own slots so picker browsing can
   * never evict conversation thumbnails and vice versa. */
  SDL_Texture *picker_tex[PICKER_MEDIA_CACHE];
  char picker_key[PICKER_MEDIA_CACHE][MEDIA_KEY_SIZE];
  int picker_w[PICKER_MEDIA_CACHE], picker_h[PICKER_MEDIA_CACHE];
  unsigned picker_tick[PICKER_MEDIA_CACHE];
  unsigned picker_clock;
} App;

static const char *module_name(RFModule module)
{
  return module == RF_MESS ? "MESS" : "FLOOR";
}

static void destroy_texture(SDL_Texture *texture)
{
  if (texture) SDL_DestroyTexture(texture);
}

#ifdef RF_NATIVE_NOC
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
  int slot = 0;
  for (int i = 1; i < MEDIA_CACHE; ++i)
    if (!app->media_tex[i] || app->media_tick[i] < app->media_tick[slot]) slot = i;
  destroy_texture(app->media_tex[slot]);
  SDL_Texture *tex = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_ABGR8888,
                                       SDL_TEXTUREACCESS_STATIC, w, h);
  if (!tex) { free(rgba); return; }
  SDL_UpdateTexture(tex, NULL, rgba, (size_t)w * 4);
  free(rgba);
  app->media_tex[slot] = tex;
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
  int slot = 0;
  for (int i = 1; i < PICKER_MEDIA_CACHE; ++i)
    if (!app->picker_tex[i] ||
        app->picker_tick[i] < app->picker_tick[slot]) slot = i;
  destroy_texture(app->picker_tex[slot]);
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

#ifdef RF_NATIVE_NOC
typedef struct { App *app; const RFEntry *item; int index; } PfCtx;

static int pf_part(const RFPart *p, void *ctx)
{
  PfCtx *pc = ctx;
  if (p->kind == 'e' && p->avail) {
    char key[MEDIA_KEY_SIZE];
    (void)rf_media_key_of(key, sizeof key, pc->app->thread, pc->item->id, pc->index);
    if (media_cache_find(pc->app, key) < 0)
      rf_noc_worker_media_request(pc->app->noc, pc->app->thread, pc->item->id,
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
  for (int i = 0; i < app->win_n; ++i) {
    const RFEntry *item = &app->win_entries[i];
    if (!item->id[0]) continue;
    PfCtx pc = { app, item, 0 };
    if (item->parts[0]) (void)rf_parts_walk(item->parts, pf_part, &pc);
    if (item->media_available) {
      char key[MEDIA_KEY_SIZE];
      (void)rf_media_key_of(key, sizeof key, app->thread, item->id, -1);
      if (media_cache_find(app, key) < 0)
        rf_noc_worker_media_request(app->noc, app->thread, item->id, -1);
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

static void fmt_age(char *out, size_t size, int64_t t)
{
  int64_t now = (int64_t)time(NULL), d = t > 0 ? now - t : -1;
  if (d < 0) (void)snprintf(out, size, "--");
  else if (d < 60) (void)snprintf(out, size, "%llds ago", (long long)d);
  else if (d < 3600) (void)snprintf(out, size, "%lldm ago", (long long)(d / 60));
  else if (d < 86400) (void)snprintf(out, size, "%lldh ago", (long long)(d / 3600));
  else (void)snprintf(out, size, "%lldd ago", (long long)(d / 86400));
}

static int row_height(const App *app) { return app->screen == LIST ? 60 : 86; }
static int area_height(const App *app) { return app->height - HEAD - FOOT; }

/* NOC-connected FLOOR lists render the session run model instead of raw
 * threads; the control strip and search field shift the list window down. */
static int sessions_mode(const App *app)
{
  return app->screen == LIST && app->networked && app->module == RF_FLOOR;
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
  return app->screen == LIST && app->module == RF_MESS && app->networked;
}
static int list_top(const App *app)
{
  return HEAD + (sessions_mode(app) ? CTRL_H + (app->search_on ? SRCH_H : 0) :
                 service_filter_on(app) ? CTRL_H : 0);
}
static int list_height(const App *app)
{
  return area_height(app) - (list_top(app) - HEAD);
}
// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
static SDL_Rect chip_box(int i) { return (SDL_Rect){ 16 + i * 82, HEAD + 2, 78, 30 }; }
static SDL_Rect search_box(void) { return (SDL_Rect){ 16, HEAD + CTRL_H + 2, 328, SRCH_H - 4 }; }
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
  if (!app->reply_root[0] ||
      rf_store_thread_reply_count(&app->store, app->module, app->thread,
                                  app->reply_root, &count) != SQLITE_OK)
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
  if (sessions_mode(rc->app)) return (long)rc->app->smodel.count;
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
  if (rc->frozen || rc->screen == HOME || sessions_mode(app)) return;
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
    (service_filter_on(app) && app->service[0] ?
      rf_store_threads_at_service(&app->store, rc->module, app->service, want,
                                  app->win_threads, (size_t)need, &got) :
      rf_store_threads_at(&app->store, rc->module, want,
                          app->win_threads, (size_t)need, &got)) :
    app->view_root[0] ?
      rf_store_thread_replies_at(&app->store, rc->module, app->thread,
                                 app->view_root, want, app->win_entries,
                                 (size_t)need, &got) :
      rf_store_entries_at(&app->store, rc->module, app->thread, want,
                          app->win_entries, (size_t)need, &got);
  if (rc2 == SQLITE_OK) {
    app->win_first = want;
    app->win_n = (int)got;
    app->dirty = 1;
#ifdef RF_NATIVE_NOC
    if (rc->screen != LIST && rc->module == RF_MESS) prefetch_entries(app);
#endif
  } else {
    app->notice = "Local database error";
  }
}

static RFState row_state(void *ctx, int row)
{
  return state_for(((RowCtx *)ctx)->app, ELEM_ROWS + row);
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
  (void)width;
  RowCtx *rc = ctx;
  App *app = rc->app;
  int height = rc->screen == LIST ? 60 : 86;
  if (rc->screen == LIST && sessions_mode(app)) {
    if (row >= (long)app->smodel.count) return;
    const RFUnit *u = &app->smodel.units[row];
    rf_plate(renderer, (SDL_Rect){ 16 + dx, y + 4, 328, height - 9 },
             theme, row_state(ctx, row));
    if (u->unread) rf_fill(renderer, (SDL_Rect){ 22 + dx, y + 12, 6, 6 }, theme->signal);
    char age[32];
    fmt_age(age, sizeof age, u->updated);
    label(app, u->title, 36 + dx, y + 10, 196, 16, 1, 1, theme->ink);
    label(app, u->status[0] ? u->status : "idle", 240 + dx, y + 12, 96, 12, 1, 1, theme->signal);
    label(app, u->agent[0] ? u->agent : "adhoc", 36 + dx, y + 34, 180, 12, 1, 0, theme->dim);
    label(app, age, 240 + dx, y + 34, 96, 12, 1, 0, theme->dim);
    return;
  }
  if (rc->screen == LIST) {
    long idx = (long)row - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFThread *item = &app->win_threads[idx];
    rf_plate(renderer, (SDL_Rect){ 16 + dx, y + 4, 328, height - 9 },
             theme, row_state(ctx, row));
    label(app, item->title, 33 + dx, y + 18, 265, 17, 1, 1, theme->ink);
    label(app, ">", 310 + dx, y + 18, 20, 15, 1, 1, theme->brass);
    /* MESS only: a small outbox marker projected from committed SQLite
     * state (one bounded index-local read per visible row, the same
     * pattern as the reaction summaries). Accepted sends never mark. */
    if (app->networked && app->module == RF_MESS) {
      int urgent = 0;
      RFSendState mark = RF_QUEUED;
      if (rf_store_thread_send_state(&app->store, app->module, item->id,
                                     (int64_t)time(NULL) - 86400,
                                     &urgent, &mark) == SQLITE_OK && urgent) {
        char text[48];
        (void)snprintf(text, sizeof text, "OUTBOX · %s", outbox_label(mark));
        label(app, text, 33 + dx, y + 40, 265, 12, 1, 0,
              mark == RF_FAILED ? theme->brass : theme->dim);
      }
    }
  } else if ((long)row < rc->count) {
    long d = rc->count - 1 - (long)row;
    long idx = d - app->win_first;
    if (idx < 0 || idx >= app->win_n) return;
    const RFEntry *item = &app->win_entries[idx];
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, 326, height - 10 }, theme->plate);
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
      if (app->module == RF_MESS && !app->view_root[0]) {
        char summary[256];
        size_t len = strlen(body);
        if (reactions_summary(&app->store, app->module, app->thread, item->id,
                              summary, sizeof summary) &&
            len + strlen(summary) + 2 < sizeof body)
          (void)snprintf(body + len, sizeof body - len, " %s", summary);
      }
      text = body;
    }
    label(app, item->author, 32 + dx, y + 10, 270, 13, 1, 1, theme->brass);
    label(app, text, 32 + dx, y + 31, 293, 15, 2, 0,
          item->redacted ? theme->dim : theme->ink);
    {
      /* Thumbnails match the cached keys for this thread and entry; the
       * key layout lives in parts.h. */
      int matches = 0, drawn = 0, tx = 32 + dx;
      for (int i = 0; i < MEDIA_CACHE; ++i)
        if (app->media_tex[i] &&
            rf_media_key_match(app->media_key[i], app->thread, item->id))
          ++matches;
      for (int i = 0; i < MEDIA_CACHE && drawn < 6; ++i) {
        if (!app->media_tex[i] ||
            !rf_media_key_match(app->media_key[i], app->thread, item->id))
          continue;
        int th = 20;
        int tw = app->media_w[i] * th / (app->media_h[i] ? app->media_h[i] : 1);
        if (tw < 8) tw = 8;
        if (tw > 96) tw = 96;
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
  } else {
    long q = (long)row - rc->count;
    if (q < 0 || (size_t)q >= rc->pending_n) return;
    const RFSend *item = &app->win_pending[rc->pending_n - (size_t)q - 1];
    rf_plate(renderer, (SDL_Rect){ 43 + dx, y + 5, 300, height - 10 },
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
static SDL_Rect tool_box(int i) { return (SDL_Rect){ 16 + i * 64, 90, 60, 18 }; }

/* FLOOR session detail shows an action toolbar mirroring the NOC web gates. */
static int tools_visible(const App *app)
{
  return app->networked && app->module == RF_FLOOR &&
    app->screen == DETAIL && app->session_detail;
}
static int tools_hit(App *app, int x, int y)
{
  if (!tools_visible(app)) return ELEM_NONE;
  for (int i = 0; i < 5; ++i)
    if (inside(tool_box(i), x, y)) return ELEM_TOOL0 + i;
  return ELEM_NONE;
}

#ifdef RF_NATIVE_NOC
/* Minimal JSON string escaper for action bodies. */
static void json_put(char *out, size_t size, const char *text)
{
  size_t n = 0;
  for (const char *p = text; *p && n + 6 < size; ++p) {
    if (*p == '"' || *p == '\\') out[n++] = '\\', out[n++] = *p;
    else if (*p == '\n') out[n++] = '\\', out[n++] = 'n';
    else if ((unsigned char)*p < 0x20) out[n++] = ' ';
    else out[n++] = *p;
  }
  out[n] = '\0';
}

static void tool_action(App *app, int tool)
{
  char path[512];
  char body[2048] = { 0 };
  if (rf_noc_worker_busy(app->noc)) {
    app->notice = "Action in flight";
    return;
  }
  const char *kind = NULL;
  switch (tool) {
    case 0:
      (void)snprintf(path, sizeof path, "/api/pi-sessions/%s/read", app->thread);
      kind = "read";
      break;
    case 1:
      if (!app->request_id[0] || !app->can_wrap) {
        app->notice = "Wrap-up not available";
        return;
      }
      (void)snprintf(path, sizeof path, "/api/requests/%s/wrap-up", app->request_id);
      kind = "wrap-up";
      break;
    case 2:
      if (!app->request_id[0] || !app->can_cancel) {
        app->notice = "Cancel not available";
        return;
      }
      if (app->arm <= (int)app->frame) {
        app->arm = (int)app->frame + 300;
        app->dirty = 1;
        return;
      }
      (void)snprintf(path, sizeof path, "/api/requests/%s/cancel", app->request_id);
      kind = "cancel";
      break;
    case 3:
      if (app->stats_open) {
        app->stats_open = 0;
        app->dirty = 1;
        return;
      }
      if (app->stats_n) {
        app->stats_open = 1;
        app->dirty = 1;
        return;
      }
      (void)snprintf(path, sizeof path, "%s", app->thread);
      kind = "statistics";
      break;
    default:
      app->steer = !app->steer;
      app->dirty = 1;
      return;
  }
  if (!rf_noc_worker_action(app->noc, kind, path, body[0] ? body : NULL))
    app->notice = "Could not queue action";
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
#ifdef RF_NATIVE_NOC
  if (!app->networked || !app->noc || app->picker_view != 2) return;
  int cap = picker_row_cap(app);
  if (cap > PICKER_MEDIA_CACHE) cap = PICKER_MEDIA_CACHE;
  size_t n = app->picker_assets_n < (size_t)cap
    ? app->picker_assets_n : (size_t)cap;
  for (size_t i = 0; i < n; ++i) {
    char event[RF_PACK_MEDIA_EVENT_SIZE], key[MEDIA_KEY_SIZE];
    if (rf_pack_media_event_of(event, sizeof event, app->picker_pack,
                               app->picker_assets[i].id) != 0)
      continue;
    (void)rf_media_key_of(key, sizeof key, app->thread, event, 0);
    if (picker_cache_find(app, key) < 0)
      (void)rf_noc_worker_pack_media_request(app->noc, app->thread,
                                             app->picker_pack,
                                             app->picker_assets[i].id);
  }
#else
  (void)app;
#endif
}

static void picker_refresh(App *app)
{
  if (!app->picker_view) return;
  size_t n = 0;
  /* Always refresh the catalog so the selected pack's imported flag stays
   * current after a gated import re-fetches it worker-side. */
  app->picker_pack_total = 0;
  (void)rf_store_pack_count(&app->store, app->thread, &app->picker_pack_total);
  (void)rf_store_packs_at(&app->store, app->thread, 0, app->picker_packs,
                          RF_PAGE_MAX, &n);
  app->picker_packs_n = n;
  if (app->picker_view == 2 && app->picker_pack[0]) {
    size_t an = 0;
    app->picker_asset_total = 0;
    (void)rf_store_pack_asset_count(&app->store, app->thread, app->picker_pack,
                                    &app->picker_asset_total);
    (void)rf_store_pack_assets_at(&app->store, app->thread, app->picker_pack, 0,
                                  app->picker_assets, RF_PAGE_MAX, &an);
    app->picker_assets_n = an;
  }
  picker_prefetch(app);
}

/* Whether the currently selected pack is already imported; unknown packs are
 * treated as imported so the import affordance never shows for them. */
static int picker_pack_imported(const App *app)
{
  for (size_t i = 0; i < app->picker_packs_n; ++i)
    if (!strcmp(app->picker_packs[i].id, app->picker_pack))
      return app->picker_packs[i].imported;
  return 1;
}

static void picker_fetch(App *app, const char *kind, const char *room,
                         const char *pack)
{
#ifdef RF_NATIVE_NOC
  if (!app->networked || !app->noc) return;
  if (rf_noc_worker_busy(app->noc)) { app->notice = "Action in flight"; return; }
  if (!rf_noc_worker_action(app->noc, kind, room, pack))
    app->notice = "Could not queue action";
#else
  (void)app; (void)kind; (void)room; (void)pack;
#endif
}

static void picker_open(App *app)
{
  app->picker_view = 1;
  app->picker_pack[0] = '\0';
  app->picker_kind[0] = '\0';
  picker_refresh(app);                         /* committed rows first */
  picker_fetch(app, "packs", app->thread, NULL); /* then refresh fresh */
  app->dirty = 1;
}

static void picker_close(App *app)
{
  app->picker_view = 0;
  app->dirty = 1;
}

static void picker_select_pack(App *app, size_t index)
{
  if (app->picker_view != 1 || index >= app->picker_packs_n) return;
  (void)snprintf(app->picker_pack, sizeof app->picker_pack, "%s",
                 app->picker_packs[index].id);
  (void)snprintf(app->picker_kind, sizeof app->picker_kind, "%s",
                 app->picker_packs[index].kind);
  app->picker_view = 2;
  picker_refresh(app);
  picker_fetch(app, "pack-assets", app->thread, app->picker_pack);
  app->dirty = 1;
}

/* Attach the highlighted asset, then close the overlay so the composer shows
 * the result. A sticker replaces the composition and is sent alone; an inline
 * emoji is appended as a placeholder. */
static void picker_attach(App *app, size_t index)
{
  if (app->picker_view != 2 || index >= app->picker_assets_n) return;
  const RFPackAsset *asset = &app->picker_assets[index];
  if (!strcmp(app->picker_kind, "sticker")) {
    RFArtworkOut out;
    rf_artwork_init(&out, app->artwork, sizeof app->artwork);
    if (rf_artwork_add_sticker(&out, app->picker_pack, asset->id) != 0) {
      app->notice = "Sticker selection failed";
      return;
    }
    app->draft[0] = '\0';
    app->composition[0] = '\0';
    app->emoji_n = 0;            /* a sticker is sent alone */
    app->notice = "Sticker attached";
  } else {
    if (app->emoji_n >= RF_ARTWORK_MAX) {
      app->notice = "At most 16 custom emoji";
      return;
    }
    app->artwork[0] = '\0';      /* switch from sticker to inline emoji */
    size_t used = strlen(app->draft);
    const char *sep = used && app->draft[used - 1] != ' ' ? " " : "";
    char token[32];
    int tn = snprintf(token, sizeof token, "%s[LINE emoji %zu]", sep,
                      app->emoji_n + 1);
    if (tn < 0 || used + (size_t)tn + 1 > sizeof app->draft) {
      app->notice = "Draft full";
      return;
    }
    memcpy(app->draft + used, token, (size_t)tn + 1);
    (void)snprintf(app->emoji_tokens[app->emoji_n].pack,
                   sizeof app->emoji_tokens[app->emoji_n].pack, "%s",
                   app->picker_pack);
    (void)snprintf(app->emoji_tokens[app->emoji_n].asset,
                   sizeof app->emoji_tokens[app->emoji_n].asset, "%s",
                   asset->id);
    app->emoji_n++;
    app->notice = "Emoji attached";
  }
  picker_close(app);
}

#ifdef RF_NATIVE_NOC
/* Resolve the draft into the exact text and flat artwork to queue. A selected
 * sticker is sent alone with empty text; otherwise the [LINE emoji N]
 * placeholders are resolved by rf_compose_resolve (parts.h), mirroring the NOC
 * web composer's parseDraft. artwork is empty for a plain send. */
static void rf_compose_send(const App *app, char *text, size_t text_cap,
                            char *artwork, size_t artwork_cap)
{
  if (!text_cap) return;
  artwork[0] = '\0';
  if (app->artwork[0]) {                 /* sticker: sent alone */
    text[0] = '\0';
    (void)snprintf(artwork, artwork_cap, "%s", app->artwork);
    return;
  }
  if (!app->emoji_n) {                   /* plain send */
    (void)snprintf(text, text_cap, "%s", app->draft);
    return;
  }
  RFArtChoice choices[RF_ARTWORK_MAX];
  for (size_t i = 0; i < app->emoji_n; ++i) {
    choices[i].pack = app->emoji_tokens[i].pack;
    choices[i].asset = app->emoji_tokens[i].asset;
  }
  RFArtworkOut out;
  rf_artwork_init(&out, artwork, artwork_cap);
  rf_compose_resolve(app->draft, choices, app->emoji_n, text, text_cap, &out);
}
#endif

/* Interactive element under a point; mirrors the hit order of click(). */
static int hit(App *app, int x, int y)
{
  if (app->stats_open) {
    if (inside((SDL_Rect){ 140, app->height - 92, 80, 30 }, x, y))
      return ELEM_STATCLOSE;
    return ELEM_NONE;
  }
  if (app->reply_open) {
    if (inside(reply_close_box(), x, y)) return ELEM_REPLYCLOSE;
    if (reply_thread_count(app) > 0 && inside(reply_thread_box(), x, y))
      return ELEM_THREADOPEN;
    return ELEM_NONE;
  }
  if (app->picker_view) {
    /* The picker is a modal over the composer: swallow every other hit. */
    if (inside(picker_close_box(app), x, y)) return ELEM_PICKERCLOSE;
    if (app->picker_view == 2) {
      if (inside(picker_back_box(app), x, y)) return ELEM_PICKERBACK;
      if (!picker_pack_imported(app) && inside(picker_import_box(app), x, y))
        return ELEM_PICKERIMPORT;
      int cap = picker_row_cap(app);
      size_t n = app->picker_assets_n < (size_t)cap
        ? app->picker_assets_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) return ELEM_ROWS + i;
    } else {
      int cap = picker_row_cap(app);
      size_t n = app->picker_packs_n < (size_t)cap
        ? app->picker_packs_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) return ELEM_ROWS + i;
    }
    return ELEM_NONE;
  }
  if (app->screen == HOME) {
    if (inside(finish_box(app), x, y)) return ELEM_FINISH;
    for (int i = 0; i < 2; ++i)
      if (inside(card_box(i), x, y)) return i ? ELEM_FLOOR : ELEM_MESS;
    return ELEM_NONE;
  }
  if (inside(back_box(), x, y)) return ELEM_BACK;
  if (app->screen == DETAIL) {
    int tool = tools_hit(app, x, y);
    if (tool != ELEM_NONE) return tool;
    if (app->networked && app->module == RF_MESS &&
        inside(picker_open_box(app), x, y))
      return app->artwork[0] ? ELEM_PICKERCLEAR : ELEM_PICKER;
    if (inside(composer_box(app), x, y)) return ELEM_COMPOSER;
    if (inside(queue_box(app), x, y)) return ELEM_QUEUE;
    return ELEM_NONE;
  }
  if (sessions_mode(app)) {
    for (int i = 0; i < 4; ++i)
      if (inside(chip_box(i), x, y)) return ELEM_SCOPE + i;
    if (app->search_on && inside(search_box(), x, y)) return ELEM_FIND;
  }
  if (service_filter_on(app)) {
    for (int i = 0; i < 4; ++i)
      if (inside(chip_box(i), x, y)) return ELEM_SERVICE0 + i;
  }
  if (app->count > 0 && y >= list_top(app) && y < list_top(app) + list_height(app) &&
      x >= 16 && x < 344) {
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->lv, &model, list_top(app), y,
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
    case ELEM_MESS: *out = card_box(0); return 1;
    case ELEM_FLOOR: *out = card_box(1); return 1;
    case ELEM_PICKER: *out = picker_open_box(app); return 1;
    case ELEM_PICKERCLEAR: *out = picker_open_box(app); return 1;
    case ELEM_PICKERCLOSE: *out = picker_close_box(app); return 1;
    case ELEM_PICKERIMPORT: *out = picker_import_box(app); return 1;
    case ELEM_PICKERBACK: *out = picker_back_box(app); return 1;
    case ELEM_THREADOPEN:
      if (app->reply_open) { *out = reply_thread_box(); return 1; }
      break;
    default: break;
  }
  if (id >= ELEM_SCOPE && id <= ELEM_FIND && sessions_mode(app)) {
    *out = chip_box(id - ELEM_SCOPE); return 1;
  }
  if (id >= ELEM_SERVICE0 && id < ELEM_SERVICE0 + 4 && service_filter_on(app)) {
    *out = chip_box(id - ELEM_SERVICE0); return 1;
  }
  if (id >= ELEM_TOOL0 && id < ELEM_TOOL0 + 5 && tools_visible(app)) {
    *out = tool_box(id - ELEM_TOOL0); return 1;
  }
  if (app->picker_view && id >= ELEM_ROWS && id < ELEM_ROWS + RF_PAGE_MAX) {
    *out = picker_row_box(id - ELEM_ROWS); return 1;
  }
  if (id >= ELEM_ROWS && app->screen == LIST && app->count > 0) {
    int i = id - ELEM_ROWS;
    if (i >= 0 && (long)i < app->count) {
      int s = rf_scroll_clamp((int)app->lv.pos, list_height(app),
                              row_height(app), total_rows(app));
      *out = (SDL_Rect){ 16, list_top(app) + i * row_height(app) - s + 4,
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
  if (live && v->screen == DETAIL && tools_visible(app)) {
    static const char *const labels[] = { "READ", "WRAP", "CANCEL", "STATS", "STEER" };
    for (int i = 0; i < 5; ++i) {
      RFState state = state_for(app, ELEM_TOOL0 + i);
      if (i == 4 && app->steer) state = RF_STATE_PRESSED;
      const char *text = labels[i];
      if (i == 2 && app->arm > (int)app->frame) text = "CONFIRM";
      badge(app, (SDL_Rect){ tool_box(i).x + dx, tool_box(i).y, tool_box(i).w,
                             tool_box(i).h }, text, state);
    }
  }
  {
    int top = v->screen == LIST ? list_top(app) : HEAD;
    int high = v->screen == LIST ? list_height(app) : area_height(app);
    RowCtx rc = { app, v->screen, v->module, v->count, v->pending_n, !live };
    RFListModel model = make_model(&rc);
    rf_list_draw(v->lv, &model, app->renderer, theme, top,
                 WIDTH, high, dx, anim, exitp);
  }
  if (live && service_filter_on(app)) {
    for (int i = 0; i < 4; ++i) {
      RFState state = state_for(app, ELEM_SERVICE0 + i);
      if (!strcmp(app->service, service_values[i])) state = RF_STATE_PRESSED;
      /* "iMessage" needs the extra room a 12 px label gives in the chip. */
      SDL_Rect box = chip_box(i);
      rf_plate(app->renderer, box, theme, state);
      label(app, service_labels[i], box.x + 10, box.y + 9, box.w - 18, 12, 1, 1,
            theme->brass);
    }
  }
  if (live && sessions_mode(app)) {
    static const char *const scopes[] = { "RUNS", "PI" };
    static const char *const sorts[] = { "SUBMIT", "UPDATED" };
    badge(app, chip_box(0), scopes[app->q.scope == RF_SCOPE_MANAGED ? 0 : 1],
          state_for(app, ELEM_SCOPE));
    badge(app, chip_box(1), sorts[app->q.sort == RF_SORT_SUBMITTED ? 0 : 1],
          state_for(app, ELEM_SORT));
    badge(app, chip_box(2), app->q.unread ? "UNREAD" : "ALL",
          state_for(app, ELEM_UNREAD));
    badge(app, chip_box(3), app->search_on ? "CLOSE" : "FIND",
          state_for(app, ELEM_FIND));
    if (app->search_on) {
      rf_plate(app->renderer, search_box(), theme, RF_STATE_NORMAL);
      label(app, app->search[0] ? app->search : "Search sessions",
            search_box().x + 12, search_box().y + 8, 300, 13, 1, 0,
            app->search[0] ? theme->ink : theme->dim);
    }
  }
  if (v->screen == DETAIL && !app->view_root[0] &&
      (!app->networked || (live && app->can_queue) ||
       (live && tools_visible(app)))) {
    int y = app->height - FOOT;
    SDL_Rect box = composer_box(app);
    box.x += dx;
    rf_plate(app->renderer, box, theme, state_for(app, ELEM_COMPOSER));
    const char *prompt = v->module == RF_MESS ? "Write a message" :
      app->networked && !app->thread[0] ? "Write a goal" :
      app->steer ? "Steer instruction" :
      app->session_managed ? "Write a reply" : "Write a follow-up";
    if (live && app->composition[0]) prompt = app->composition;
    else if (live && app->artwork[0]) prompt = "Sticker attached";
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
    rf_list_bar(&app->lv, &model, app->renderer, theme, list_top(app),
                WIDTH, list_height(app));
  }
  if (app->stats_open) {
    rf_plate(app->renderer, (SDL_Rect){ 12, 70, 336, app->height - 140 },
             theme, RF_STATE_NORMAL);
    label(app, "SESSION STATISTICS", 28, 86, 300, 18, 1, 1, theme->brass);
    for (size_t i = 0; i < app->stats_n; ++i)
      label(app, app->stats_lines[i], 28, 118 + i * 26, 304, 13, 1, 0, theme->ink);
    badge(app, (SDL_Rect){ 140, app->height - 92, 80, 30 }, "CLOSE",
          state_for(app, ELEM_STATCLOSE));
  }
  if (app->reply_open && app->screen == DETAIL) {
    rf_plate(app->renderer, reply_plate(), theme, RF_STATE_NORMAL);
    label(app, "QUOTED MESSAGE", 28, 86, 300, 18, 1, 1, theme->brass);
    label(app, app->reply_author, 28, 116, 304, 13, 1, 1, theme->signal);
    label(app, app->reply_body, 28, 142, 304, 14, 6, 0, theme->ink);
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
  if (app->picker_view) {
    rf_plate(app->renderer, picker_plate(app), theme, RF_STATE_NORMAL);
    int cap = picker_row_cap(app);
    if (app->picker_view == 1) {
      label(app, "LINE PACKS", 28, 76, 300, 18, 1, 1, theme->brass);
      size_t n = app->picker_packs_n < (size_t)cap
        ? app->picker_packs_n : (size_t)cap;
      if (!n)
        label(app, app->picker_pack_total ? "Loading packs…"
                                          : "No packs available",
              28, PICKER_TOP, 304, 14, 1, 0, theme->dim);
      for (size_t i = 0; i < n; ++i) {
        const RFPack *pack = &app->picker_packs[i];
        char line[RF_TITLE_SIZE + 32];
        (void)snprintf(line, sizeof line, "%s%s", pack->name,
                       pack->imported ? "" : "  · not imported");
        label(app, line, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 3, 296, 14,
              1, 0, theme->ink);
        label(app, pack->kind, 32, PICKER_TOP + (int)i * PICKER_ROW_H + 21,
              296, 11, 1, 0, theme->dim);
      }
      if (app->picker_pack_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->picker_pack_total);
        label(app, more, 28, picker_button_row(app) - 18, 300, 11, 1, 0,
              theme->dim);
      }
    } else {
      label(app, app->picker_kind[0] ? app->picker_kind : "ASSETS", 28, 76,
            300, 18, 1, 1, theme->brass);
      size_t n = app->picker_assets_n < (size_t)cap
        ? app->picker_assets_n : (size_t)cap;
      if (!n)
        label(app, app->picker_asset_total ? "Loading assets…" : "No assets",
              28, PICKER_TOP, 304, 14, 1, 0, theme->dim);
      for (size_t i = 0; i < n; ++i) {
        int ty = PICKER_TOP + (int)i * PICKER_ROW_H;
        int thumb = -1;
        char event[RF_PACK_MEDIA_EVENT_SIZE];
        /* Only ready-state textures render: the key is the same one the
         * worker reap stored (parts.h media-key layout, pack event). */
        if (rf_pack_media_event_of(event, sizeof event, app->picker_pack,
                                   app->picker_assets[i].id) == 0) {
          char key[MEDIA_KEY_SIZE];
          (void)rf_media_key_of(key, sizeof key, app->thread, event, 0);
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
        label(app, app->picker_assets[i].name, thumb >= 0 ? 72 : 32, ty + 11,
              thumb >= 0 ? 256 : 296, 14, 1, 0, theme->ink);
      }
      if (app->picker_asset_total > (long)n) {
        char more[48];
        (void)snprintf(more, sizeof more, "Showing %zu of %ld", n,
                       app->picker_asset_total);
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
  const char *status = app->notice ? app->notice : app->networked ?
    "NOC  /  LOCAL CACHE" : "PREVIEW  /  SYNTHETIC DATA  /  LOCAL ONLY";
  label(app, status, 17, y + 5, 320, 11, 1, 1, theme->signal);
  if (app->networked && app->module == RF_MESS && app->screen == DETAIL &&
      !app->picker_view) {
    /* While a sticker is attached the button clears it; otherwise it opens
     * the pack picker. */
    if (app->artwork[0])
      badge(app, picker_open_box(app), "CLEAR",
            state_for(app, ELEM_PICKERCLEAR));
    else
      badge(app, picker_open_box(app), "PACKS",
            state_for(app, ELEM_PICKER));
  }
  if (app->fixture_write && app->screen == LIST && app->module == RF_FLOOR)
    badge(app, (SDL_Rect){ 17, y + 25, 125, 34 }, "New goal", RF_STATE_NORMAL);
  if (app->sparkle) sparkle_frame(app);
  if (app->slide > 0 || app->enter_t < ENTER_MAX) app->next_frame = 1;
  app->dirty = app->next_frame;
}

static int compose_ready(const App *app)
{
  /* Ready when there is sendable content: non-whitespace draft text, a
   * selected sticker (sent alone with an empty draft), or inline-emoji
   * placeholders. The IME composition must be settled. */
  return app->screen == DETAIL && (!app->networked || app->can_queue) &&
    !app->composition[0] &&
    (app->artwork[0] || app->emoji_n ||
     app->draft[strspn(app->draft, " \t\r\n")] != '\0');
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
  app->q.search = app->search;
  int rc = rf_session_build(sess_pool, ns, req_pool, nr, &app->q, &app->smodel);
  if (rc == SQLITE_OK) app->count = (long)app->smodel.count;
  else {
    app->count = 0;
    app->notice = "Session projection too large";
  }
  app->win_first = -1;
  app->win_n = 0;
}

static void open_list(App *app)
{
  long count = 0;
#ifdef RF_NATIVE_NOC
  rf_noc_worker_select(app->noc, app->module, "");
#endif
  if (sessions_mode(app)) {
    sessions_rebuild(app);
  } else {
    if (service_filter_on(app)) {
      char pref[RF_SMALL_SIZE] = "";
      if (rf_store_pref_get(&app->store, SERVICE_PREF, pref, sizeof pref) == SQLITE_OK)
        (void)snprintf(app->service, sizeof app->service, "%s", pref);
    }
    if (rf_store_thread_count_service(&app->store, app->module,
                                      app->service[0] ? app->service : NULL,
                                      &count) == SQLITE_OK)
      app->count = count;
    else {
      app->count = 0;
      app->notice = "Local database error";
    }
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
  /* Thread browsing counts the committed replies under view_root; the
   * conversation keeps the entries count. Both are immediate reads. */
  int ok = app->view_root[0] ?
    rf_store_thread_reply_count(&app->store, app->module, app->thread,
                                app->view_root, &count) :
    rf_store_entry_count(&app->store, app->module, app->thread, &count);
  if (ok == SQLITE_OK)
    app->count = count;
  else {
    app->count = 0;
    app->notice = "Local database error";
  }
  size_t n = 0;
  if (app->view_root[0]) {
    n = 0; /* Thread browsing shows replies only; the outbox stays hidden. */
  } else if (rf_store_outbox(&app->store, app->module, app->thread,
                             app->win_pending, OUTBOX_MAX, &n) != SQLITE_OK) {
    n = 0;
  }
  app->pending_n = n;
  app->win_first = -1;
  app->win_n = 0;
  app->dirty = 1;
}

/* Per-chat drafts: the composer buffer is the only in-memory draft state;
 * the store keeps it per (module,thread) so drafts survive navigation and
 * restarts. go() clears the buffer on every transition, so the load happens
 * here, right after the destination conversation has been selected. */
static void draft_load(App *app)
{
  app->draft[0] = '\0';
  (void)rf_store_draft_get(&app->store, app->module, app->thread,
                           app->draft, sizeof app->draft);
}

/* Persist the current draft whenever the composer closes or the conversation
 * changes: navigation back, backgrounding and quit all funnel through here.
 * An empty buffer clears the row so a stale draft never reappears. */
static void draft_flush(App *app)
{
  if (app->screen != DETAIL) return;
  if (app->draft[0])
    (void)rf_store_draft_set(&app->store, app->module, app->thread, app->draft);
  else
    (void)rf_store_draft_clear(&app->store, app->module, app->thread);
}

static void open_detail(App *app)
{
#ifdef RF_NATIVE_NOC
  rf_noc_worker_select(app->noc, app->module, app->thread);
#endif
  draft_load(app);
  refresh_detail(app);
  RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->lv, &model, area_height(app), INT_MAX);
  SDL_SetWindowTitle(app->window, app->title);
}

/* Thread browsing: swap the detail list to the committed replies under the
 * root revealed by the reply inspector. The count and the window are small
 * index-local reads of committed SQLite state; the render loop never
 * fetches, parses or decodes thread relations itself. */
static void open_thread(App *app)
{
  (void)snprintf(app->view_root, sizeof app->view_root, "%s", app->reply_root);
  app->reply_open = 0;
  refresh_detail(app);
  RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->lv, &model, area_height(app), INT_MAX);
  app->dirty = 1;
}

static void ghost_clear(Ghost *g)
{
  memset(g, 0, sizeof *g);
}

/* Push or pop a screen, keeping the outgoing view for the slide transition. */
static void boot(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void go(App *app, Screen next, int dir)
{
  boot("nav: %d->%d dir=%d\n", app->screen, next, dir);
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
  app->reply_open = 0;
  app->view_root[0] = '\0';
  app->screen = next;
  app->dir = dir;
  app->slide = SLIDE_FRAMES;
  app->enter_t = 0;
  app->dirty = 1;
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
  long d = app->count - 1 - row;
  long idx = d - app->win_first;
  if (idx < 0 || idx >= app->win_n) return;
  const RFEntry *item = &app->win_entries[idx];
  if (!item->reply_to[0]) return;
  int found = 0;
  RFEntry root;
  if (rf_store_entry_get(&app->store, app->module, app->thread,
                         item->reply_to, &found, &root) != SQLITE_OK) {
    app->notice = "Local database error";
  } else if (!found) {
    app->notice = "Original message unavailable";
  } else {
    (void)snprintf(app->reply_author, sizeof app->reply_author, "%s",
                   root.author);
    (void)snprintf(app->reply_root, sizeof app->reply_root, "%s",
                   item->reply_to);
    reply_project(&root, app->reply_body, sizeof app->reply_body);
    app->reply_open = 1;
  }
  app->dirty = 1;
}

static void click(App *app, int x, int y)
{
  if (app->stats_open) {
    if (inside((SDL_Rect){ 140, app->height - 92, 80, 30 }, x, y)) {
      app->stats_open = 0;
      app->dirty = 1;
    }
    return;
  }
  if (app->reply_open) {
    if (inside(reply_close_box(), x, y)) {
      app->reply_open = 0;
      app->dirty = 1;
    } else if (reply_thread_count(app) > 0 &&
               inside(reply_thread_box(), x, y)) {
      open_thread(app);
    }
    return;
  }
  if (app->picker_view) {
    if (inside(picker_close_box(app), x, y)) { picker_close(app); return; }
    if (app->picker_view == 2) {
      if (inside(picker_back_box(app), x, y)) {
        app->picker_view = 1;
        picker_refresh(app);
        app->dirty = 1;
        return;
      }
      if (!picker_pack_imported(app) && inside(picker_import_box(app), x, y)) {
        picker_fetch(app, "import-pack", app->thread, app->picker_pack);
        app->dirty = 1;
        return;
      }
      int cap = picker_row_cap(app);
      size_t n = app->picker_assets_n < (size_t)cap
        ? app->picker_assets_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) { picker_attach(app, (size_t)i); return; }
    } else {
      int cap = picker_row_cap(app);
      size_t n = app->picker_packs_n < (size_t)cap
        ? app->picker_packs_n : (size_t)cap;
      for (int i = 0; i < (int)n; ++i)
        if (inside(picker_row_box(i), x, y)) { picker_select_pack(app, (size_t)i); return; }
    }
    return;
  }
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
    if (last == DETAIL) { SDL_StopTextInput(); draft_flush(app); }
    if (last == DETAIL && app->view_root[0]) {
      /* Leave thread browsing for the conversation history. */
      app->view_root[0] = '\0';
      refresh_detail(app);
      RowCtx rc = { app, app->screen, app->module, app->count,
                    app->pending_n, 0 };
      RFListModel model = make_model(&rc);
      rf_list_scroll_to(&app->lv, &model, area_height(app), INT_MAX);
      return;
    }
    go(app, last == LIST ? HOME : LIST, -1);
    if (app->screen == LIST) open_list(app);
    else SDL_SetWindowTitle(app->window, "refAInery / Foundry");
    return;
  }
  if (app->screen == DETAIL) {
    int tool = tools_hit(app, x, y);
    if (tool != ELEM_NONE) {
      tool_action(app, tool - ELEM_TOOL0);
      return;
    }
    if (app->networked && app->module == RF_MESS &&
        inside(picker_open_box(app), x, y)) {
      if (app->artwork[0]) {        /* the button clears the sticker first */
        app->artwork[0] = '\0';
        app->notice = "Sticker cleared";
      } else {
        picker_open(app);
      }
      app->dirty = 1;
      return;
    }
    if ((!app->networked || app->can_queue || tools_visible(app)) &&
        inside(composer_box(app), x, y)) {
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
      if (app->networked && app->module == RF_FLOOR && app->session_detail) {
        char path[512], body[2048];
        unsigned int id[4];
        sqlite3_randomness((int)sizeof id, id);
        char operation[64];
        (void)snprintf(operation, sizeof operation, "helm-%08x%08x%08x%08x",
                       id[0], id[1], id[2], id[3]);
        if (app->steer && app->request_id[0] && app->agent_id[0]) {
          (void)snprintf(path, sizeof path, "/api/requests/%s/agents/%s/steer",
                         app->request_id, app->agent_id);
          (void)snprintf(body, sizeof body,
                         "{\"operationId\":\"%s\",\"message\":\"", operation);
          json_put(body + strlen(body), sizeof body - strlen(body), app->draft);
          (void)strcat(body, "\"}");
          queued = rf_noc_worker_action(app->noc, "steer", path, body);
        } else if (app->session_managed && app->request_id[0]) {
          (void)snprintf(path, sizeof path, "/api/pi-sessions/%s/reply", app->thread);
          (void)snprintf(body, sizeof body,
                         "{\"operationId\":\"%s\",\"message\":\"", operation);
          json_put(body + strlen(body), sizeof body - strlen(body), app->draft);
          (void)strcat(body, "\"}");
          queued = rf_noc_worker_action(app->noc, "reply", path, body);
        } else {
          (void)snprintf(path, sizeof path, "/api/pi-sessions/%s/prompt", app->thread);
          (void)snprintf(body, sizeof body, "{\"prompt\":\"");
          json_put(body + strlen(body), sizeof body - strlen(body), app->draft);
          (void)strcat(body, "\"}");
          queued = rf_noc_worker_action(app->noc, "submit", path, body);
        }
        if (queued) {
          size_t n = 0;
          (void)rf_store_outbox(&app->store, app->module, app->thread,
                                app->win_pending, OUTBOX_MAX, &n);
          app->pending_n = n;
          app->draft[0] = '\0';
          app->composition[0] = '\0';
          /* Send handoff: the durable outbox owns the text now, so the
           * conversation's draft is cleared with it. */
          (void)rf_store_draft_clear(&app->store, app->module, app->thread);
        }
      } else if (app->networked) {
        char text[RF_TEXT_SIZE];
        char artwork[RF_ART_SIZE];
        rf_compose_send(app, text, sizeof text, artwork, sizeof artwork);
        queued = rf_noc_queue(&app->store, app->module, app->thread, text,
                              artwork[0] ? artwork : NULL);
      } else
#endif
        queued = rf_store_send(&app->store, &send) == SQLITE_OK;
      if (queued) {
        size_t n = 0;
        (void)rf_store_outbox(&app->store, app->module, app->thread,
                              app->win_pending, OUTBOX_MAX, &n);
        app->pending_n = n;
        app->draft[0] = '\0';
        app->composition[0] = '\0';
        app->artwork[0] = '\0';
        app->emoji_n = 0;
        /* Send handoff: the durable outbox owns the text now, so the
         * conversation's draft is cleared with it. */
        (void)rf_store_draft_clear(&app->store, app->module, app->thread);
      } else {
        app->notice = "Could not queue locally";
      }
      app->dirty = 1;
    }
    /* Tapping a "· reply" row opens the reply inspector; other detail
     * rows keep the previous no-op. */
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->lv, &model, list_top(app), y, list_height(app));
    if (i >= 0) {
      /* Retry affordance on a FAILED outbox entry: the tap only flips the
       * guarded store transition FAILED -> UNKNOWN on the same persisted
       * row. The worker's existing dispatch machinery then runs the SPEC
       * status lookup and re-dispatches the SAME operationId and payload
       * only if the lookup says it never landed; the UI thread performs no
       * network I/O and never creates a second operation. */
      if (app->networked && (long)i >= app->count) {
        long q = (long)i - app->count;
        if (q >= 0 && (size_t)q < app->pending_n) {
          const RFSend *item = &app->win_pending[app->pending_n - (size_t)q - 1];
          if (item->status == RF_FAILED) {
            if (rf_store_send_state(&app->store, item->operation,
                                    RF_FAILED, RF_UNKNOWN) == SQLITE_OK) {
              size_t n = 0;
              (void)rf_store_outbox(&app->store, app->module, app->thread,
                                    app->win_pending, OUTBOX_MAX, &n);
              app->pending_n = n;
              app->notice = "Retry queued; status lookup first";
            } else {
              app->notice = "Could not retry send";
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
      if (!inside(chip_box(i), x, y)) continue;
      if (i == 0) app->q.scope = app->q.scope == RF_SCOPE_MANAGED ?
        RF_SCOPE_PI : RF_SCOPE_MANAGED;
      else if (i == 1) app->q.sort = app->q.sort == RF_SORT_SUBMITTED ?
        RF_SORT_UPDATED : RF_SORT_SUBMITTED;
      else if (i == 2) app->q.unread = !app->q.unread;
      else {
        app->search_on = !app->search_on;
        if (app->search_on) SDL_StartTextInput();
        else SDL_StopTextInput();
      }
      sessions_rebuild(app);
      app->dirty = 1;
      return;
    }
    if (app->search_on && inside(search_box(), x, y)) return;
  }
  if (app->fixture_write && app->module == RF_FLOOR &&
      inside((SDL_Rect){ 17, app->height - FOOT + 25, 125, 34 }, x, y)) {
    app->thread[0] = '\0';
    app->session_detail = 0;
    snprintf(app->title, sizeof app->title, "New FLOOR goal");
    go(app, DETAIL, 1);
    open_detail(app);
    return;
  }
  if (service_filter_on(app)) {
    for (int i = 0; i < 4; ++i) {
      if (!inside(chip_box(i), x, y)) continue;
      (void)snprintf(app->service, sizeof app->service, "%s", service_values[i]);
      (void)rf_store_pref_set(&app->store, SERVICE_PREF, app->service);
      open_list(app);
      return;
    }
  }
  if (app->count > 0 && y >= list_top(app) &&
      y < list_top(app) + list_height(app) && x >= 16 && x < 344) {
    RowCtx rc = { app, app->screen, app->module, app->count, app->pending_n, 0 };
    RFListModel model = make_model(&rc);
    int i = rf_list_row_at(&app->lv, &model, list_top(app), y,
                           list_height(app));
    if (i < 0) return;
    if (sessions_mode(app)) {
      if (i < 0 || (size_t)i >= app->smodel.count) return;
      const RFUnit *u = &app->smodel.units[i];
      (void)snprintf(app->thread, sizeof app->thread, "%s",
                     u->session_key[0] ? u->session_key : u->key);
      (void)snprintf(app->title, sizeof app->title, "%s", u->title);
      app->session_detail = 1;
      app->session_managed = u->managed && u->has_request;
      (void)snprintf(app->request_id, sizeof app->request_id, "%s",
                     app->session_managed ? u->key : "");
      (void)snprintf(app->agent_id, sizeof app->agent_id, "%s", u->agent);
      app->can_cancel = rf_session_cancellable_status(u->status, u->cancel);
      app->can_wrap = rf_session_wrapup_status(u->status);
      app->steer = 0;
      go(app, DETAIL, 1);
      open_detail(app);
      return;
    }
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
  boot("ptr: ev=%d x=%d y=%d mouse=%d\n", event, x, y, mouse);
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
    case SDL_APP_WILLENTERBACKGROUND: app->background = 1; draft_flush(app); break;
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
        rf_list_scroll_to(&app->lv, &model, list_height(app),
                          app->lv.pos - (double)event->wheel.y * 48);
      }
      break;
    case SDL_TEXTINPUT:
      if (sessions_mode(app) && app->search_on) {
        size_t length = strlen(app->search);
        size_t extra = strlen(event->text.text);
        if (length + extra < RF_SMALL_SIZE) {
          memcpy(app->search + length, event->text.text, extra + 1);
          sessions_rebuild(app);
          app->dirty = 1;
        }
        break;
      }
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
        click(app, 40, list_top(app) + 12);
      else if (event->key.keysym.sym == SDLK_BACKSPACE &&
               sessions_mode(app) && app->search_on) {
        size_t n = strlen(app->search);
        if (n && !app->composition[0]) {
          while (--n > 0 && ((unsigned char)app->search[n] & 0xc0) == 0x80) {}
          app->search[n] = '\0';
          sessions_rebuild(app);
          app->dirty = 1;
        }
      }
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
  if (app->networked &&
      rf_noc_worker_outcome(app->noc, app->outcome_buf, sizeof app->outcome_buf)) {
    if (!strcmp(app->outcome_buf, "STATISTICS UPDATED")) {
      app->stats_n = 0;
      boot("stats: render start thread=%s\n", app->thread);
      int n = rf_noc_statistics_render(&app->store, app->thread,
                                       app->stats_lines, 14);
      app->stats_n = n > 0 ? (size_t)n : 0;
      boot("stats: render n=%zu\n", app->stats_n);
      if (n > 0)
        app->stats_open = 1;
      else
        app->notice = "Statistics unavailable";
    } else if (!strcmp(app->outcome_buf, "PACKS UPDATED") ||
               !strcmp(app->outcome_buf, "PACK ASSETS UPDATED")) {
      /* Catalog/assets staged off-thread; the revision handler below refreshes
       * the open picker from committed state. */
    } else if (!strcmp(app->outcome_buf, "PACKS FAILED") ||
               !strcmp(app->outcome_buf, "PACK ASSETS FAILED")) {
      app->notice = "Packs unavailable";
    } else if (app->picker_view && !strcmp(app->outcome_buf, "ACTION ACCEPTED")) {
      app->notice = "Pack imported";
    } else if (app->picker_view && !strcmp(app->outcome_buf, "ACTION REJECTED")) {
      app->notice = "Import not permitted";
    } else if (app->picker_view &&
               !strcmp(app->outcome_buf, "ACTION OUTCOME UNKNOWN")) {
      app->notice = "Import outcome unknown";
    } else {
      app->notice = app->outcome_buf;
    }
    app->dirty = 1;
  }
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
    /* Pack catalog/asset staging and the import re-fetch all bump the
     * revision; refresh the open picker from committed state here. */
    if (app->picker_view) picker_refresh(app);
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
    click(app, 40, list_top(app) + 20);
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

int main(int argc, char **argv)
{
#if defined(__APPLE__)
  char exe[1024];
  uint32_t size = sizeof exe;
  if (_NSGetExecutablePath(exe, &size) == 0) {
    char *slash = strrchr(exe, '/');
    if (slash) {
      *slash = '\0';
      (void)snprintf(exe, sizeof exe, "%s/../Documents/rf-boot.log", exe);
      boot_log = fopen(exe, "w");
    }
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
  (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait");
  flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  boot("boot: sdl-init-ok\n");
  SDL_Window *window = SDL_CreateWindow("refAInery / Foundry", SDL_WINDOWPOS_CENTERED,
    SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, flags);
  boot("boot: window=%p\n", (void *)window);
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
  boot("boot: store-open path=%s\n", path);
  rf_store_trace = trace_stage;
  if (rf_store_open(&app->store, path) != SQLITE_OK) goto cleanup;
  rf_store_trace = NULL;
  boot("boot: store-open-ok\n");
#ifdef RF_NATIVE_NOC
  if (app->noc) {
    if (!rf_noc_outbox_init(&app->store)) goto cleanup;
    app->fixture_write = rf_noc_worker_writable(app->noc);
    if (!rf_noc_worker_start(app->noc)) app->notice = "NOC worker unavailable";
    boot("boot: worker-started\n");
  }
#endif
  if (!app->networked) (void)seed(&app->store);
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
#ifdef RF_NATIVE_NOC
    reap_media(app);
#endif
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
    /* Quit is a composer close too: persist any open draft before the
     * store goes away. No-op outside DETAIL. */
    draft_flush(app);
#ifdef RF_NATIVE_NOC
    rf_noc_worker_close(app->noc);
#endif
    rf_store_close(&app->store);
    destroy_texture(app->backdrop);
    for (size_t i = 0; i < CACHE; ++i) destroy_texture(app->cache[i].texture);
    for (int i = 0; i < MEDIA_CACHE; ++i) destroy_texture(app->media_tex[i]);
    for (int i = 0; i < PICKER_MEDIA_CACHE; ++i)
      destroy_texture(app->picker_tex[i]);
    if (app->renderer) SDL_DestroyRenderer(app->renderer);
    free(app);
  }
  if (window) SDL_DestroyWindow(window);
  SDL_free(pref);
  SDL_Quit();
  return status;
}