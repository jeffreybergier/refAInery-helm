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
#include "motion.h"
#include "parts.h"
#include "screen_rows.h"
#include "session_model.h"
#include "floor_operator.h"
#include "destination.h"
#include "statistics.h"
#include "text.h"
#include "ui.h"
#include "viewport.h"
#include "store.h"
#include "photo_input.h"

#ifdef RF_NOC_CLIENT
#include "noc_assets.h"
#include "noc_media.h"
#include "noc_worker.h"
#ifdef RF_REC_BENCHMARK
#include "../tests/bench_isolation.h"
#endif
#include "noc_outbox.h"
#ifdef RF_HELM_MEDIA
#include "media_worker.h"
#include "media_ui_model.h"
#ifdef __EMSCRIPTEN__
extern int rf_web_media_namespace(char *,size_t);
#elif defined(__IPHONEOS__)
#include "../iOS/media_platform.h"
#include "media_storage.h"
#else
#include "media_host.h"
#endif
#endif
#endif

#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#ifdef RF_HELM_MEDIA
#include <emscripten/html5.h>
#endif
#endif

#define WIDTH 360
#define HEIGHT 640
#define NAV_BAR_H 44
#ifndef RF_TEXTURE_BYTES
#define RF_TEXTURE_BYTES (8u * 1024 * 1024)
#endif
#define MIN_PANE 360
#define MAX_PANE 440
#define PANE_DIVIDER 1
#define MEDIA_PREVIEWS 24
#define MEDIA_CACHE (MEDIA_PREVIEWS + 1) /* Last slot is for the open photo only. */
#define FAILED_MEDIA_CACHE 16
/* Bounded LINE pack preview cache; covers the picker's visible rows on
 * every realistic screen height and stays fixed regardless of catalog size. */
#define PICKER_MEDIA_CACHE RF_PAGE_MAX /* 64 × 128² RGBA fits the 4 MiB budget */
#define MEDIA_KEY_SIZE (RF_ID_SIZE + 528)
#define TEXT_LIMIT 3000
#include "text_cluster.h"
#if defined(__IPHONEOS__) || defined(__EMSCRIPTEN__) || defined(RF_TEST_PLATFORM_EDITOR)
#define RF_PLATFORM_EDITOR 1
#endif
#ifdef __IPHONEOS__
#include "../iOS/composer.h"
#include "../iOS/window.h"
#ifdef RF_IOS_BACKGROUND
#include "../iOS/background.h"
#endif
#ifdef RF_IOS_ACCOUNT
#include "../iOS/account.h"
#endif
#endif
#include "reader.h"
static SDL_Rect chat_fit(SDL_Rect box,int w,int h);
#include "photo_zoom.h"
#include "mail.h"
#include "file_handoff.h"
#include "markdown.h"
#include "rec_store.h"
#include "bunk_ui.h"
typedef struct {
  RFListView view;
  double limit;
  int active,kind,shift,down,start,last,dragged,stop;
  Uint32 tick;
} RFTouch;

typedef struct {
  RFTouch touch;
  int kind, offset, moving, dismiss, resizing;
  double resize_remaining;
  Uint32 start;
} RFPresentation;
#define WIN_ROWS RF_PAGE_MAX
#define WIN_OVER 24
/* FLOOR document bubbles can be empty, leaving just their chrome. */
#define CHAT_MIN_HEIGHT 35
#define CHAT_ESTIMATE 86
#define OUTBOX_MAX RF_PENDING_ROWS
#include "chat_motion.h"


#ifdef RF_HELM_MEDIA
typedef struct {
  const char *state, *reason;
  RFSyncLevel level;
  char last[64], next[64];
} MediaSyncInfo;
#endif

typedef enum { HOME, LIST, DETAIL } Screen;
/* Screen is the renderer type. Depth is the physical column in the strip:
 * Home → MESS → chat scope/inbox → detail, or Mailboxes → account → folder → reader.
 * Home → FLOOR → session collection → detail. */
enum { STATS_QUEUED=2 };
enum { WORKSPACE_DEPTH = 2, CHAT_DEPTH = 3, READER_DEPTH = 5,
#ifdef RF_HELM_MEDIA
  LAST_DEPTH = READER_DEPTH+2 /* Allow a Statistics stop before nested agents. */
#else
  LAST_DEPTH = READER_DEPTH+1
#endif
};

/* One screen's virtualized content: a total row count plus the small
 * cached DESC-ordered window that covers the visible cells. */
typedef struct {
  Screen screen;
  int depth;
  RFModule module;
  long count;
  size_t pending_n;
  const RFListView *lv;
  const char *title, *thread;
  int top, height;
  RFRowSource rows;
  RFIcon empty_icon;
  const char *empty_message;
} View;

/* Snapshot of the outgoing screen, kept while the slide transition plays. */
typedef struct {
  View view;
  RFListView lv;
  char title[RF_TITLE_SIZE], thread[RF_ID_SIZE];
  RFFrozenRows rows;
  RFStoreVersion floor_version;
} Ghost;

typedef struct {
  Screen screen;
  RFModule module;
  RFWorkspace workspace;
  RFMailView mail;
  RFRecView rec;
  BunkView bunk;
#ifdef RF_HELM_MEDIA
  struct RFMediaPane *media;
  RFDestination media_route;
  int video_dialog;
#endif
  int can_queue, writing;
  RFPhoto photo_draft;
  unsigned picking;
  int review_image,confirm_image,image_sources,failed_image,composer_focus;
  Uint32 photo_sent;
  struct {
    int measured_width,expanded,moving;
    double phase,from;
    Uint32 started;
  } composer;
  int down, dragged, y_down, y_last, stop_coast;
  int pressed, hover, pop_id, pop_age;
  Uint32 pop_started, tick_last;
  RFListView lv;
  long count;
  int win_first, win_n;
  unsigned generation;
  size_t pending_n;
  RFThread win_threads[WIN_ROWS];
  RFEntry win_entries[WIN_ROWS+1]; /* Optional older MESS neighbor, not a visible row. */
  int win_older;
  RFMarkdown documents[WIN_ROWS];
  RFDocTap tap,press;
  char tap_room[RF_ID_SIZE],tap_root[RF_ID_SIZE],tap_event[RF_ID_SIZE];
  SDL_Rect tap_box;
  int tap_tier;
  const char *copy_result;
  Uint32 copy_until;
  unsigned copy_token;
  int open_body;
  char reactions[WIN_ROWS][RF_REACTION_LABEL];
  RFChatFlag flags[WIN_ROWS];
  char read_token[44];
  int chat_width;
  RFStoreVersion chat_version;
  RFReading reading;
  RFSend win_pending[OUTBOX_MAX];
  char failed_operation[RF_OPERATION_SIZE];
  ChatMotion motion;
  RFMarkdown pending_docs[OUTBOX_MAX];
  char thread[RF_ID_SIZE], read_target[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char draft[RF_GOAL_LIMIT+1];
  int composing;
  /* Flat-encoded compose artwork selection (see parts.h), built by the LINE
   * pack picker; empty for a plain send. Validated and cleared on queue. */
  char artwork[RF_ART_SIZE];
  /* 0 closed, 1 Stickers, 2 Emoji. Each visible cell refers to its own
   * section, even when several packs share the viewport. */
  int picker_view, picker_read_pending, image_mode;
  char pack_scope[RF_ID_SIZE];
  RFPack picker_packs[RF_PAGE_MAX];
  RFSection sections[RF_PAGE_MAX];
  int picker_packs_n, picker_total, pack_first, tab_first[2], tab_shift[2];
  RFPackAsset picker_assets[RF_PAGE_MAX];
  int asset_section[RF_PAGE_MAX], asset_index[RF_PAGE_MAX];
  size_t picker_assets_n;
  struct {
    size_t marker;
    char pack[RF_PACK_ID_SIZE];
    char asset[RF_ASSET_ID_SIZE];
  } emoji_tokens[RF_ARTWORK_MAX];
  size_t emoji_n;
  RFSessionQuery q;
  RFSessionModel smodel;
  RFStoreVersion session_version;
  char list_cursor[RF_CURSOR_SIZE];
  struct {
    char selection[RF_ID_SIZE], cursor[RF_CURSOR_SIZE];
    char read_key[65];
    int mark_unread;
  } goal_action;
  RFSessionQuery built_query;
  char built_search[RF_SMALL_SIZE];
  char group[RF_OPERATION_SIZE], participant[RF_SMALL_SIZE];
  int agents_open, more_open, agent_first, agent_root, agent_begin, agent_count;
  int search_on, list_menu, confirm_read_all;
  RFRoots roots;
  int goal_open,goal_first,goal_focus;
  char search[RF_SMALL_SIZE];
  int steer, cancel_armed, session_detail, session_managed, can_cancel, can_wrap, request_only;
  RFFloorAccess access;
  RFFloorPanel panel;
  char card_owner[128];
  int delegation_landing; /* 1 assignment, 2 final report; pending across backfill. */
  char cancel_target[RF_OPERATION_SIZE];
  RFMailQuery trash_target;
  RFPresentation presentation;
  int menu_focus, expanded, sheet_drag;
  /* Explicit chat destination; "" includes unclassified rooms. */
  char service[RF_SMALL_SIZE];
  char request_id[RF_OPERATION_SIZE];
  char agent_id[RF_SMALL_SIZE];
  RFStatistics stats;
  int stats_open, stats_loading, stats_ready, stats_scroll, stats_scope, bucket, span;
  int stats_tab, stats_menu, agent_order, tool_order, stats_model, stats_coverage, lead_only;
  char stats_key[RF_ID_SIZE], from_stats[65], stats_anchor[65];
  int stats_offset, stats_editor;
  RFFloorTimeline timeline;
  int scrubbing, seek_x, seek_pending;
  int tier, tier_open, tier_pending, newest;
  int projection_queued, pending_errors;
  int64_t activity_line; /* First spawn, retained while Chat backfills older pages. */
  /* Reply inspector: the quoted root revealed by tapping a "· reply" row. */
  int reply_open;
  RFReader reader;
  RFDestination floor_destination;
  char floor_id[RF_OPERATION_SIZE];
  RFPhotoZoom zoom;
  char photo[RF_ID_SIZE], selection_root[RF_ID_SIZE];
#ifdef RF_NOC_CLIENT
  int64_t photo_source;
#endif
  double parent_pos;
  RFReading parent_anchor;
  char reply_author[RF_TITLE_SIZE];
  char reply_body[RF_TEXT_SIZE];
  char reply_root[RF_ID_SIZE];
  /* Thread browsing: when view_root[0] is set, DETAIL renders the committed
   * replies under that root instead of the conversation history. */
  char view_root[RF_ID_SIZE];
  const char *notice;
  char toast[256];
  Uint32 toast_until;
} Pane;

typedef struct {
  Pane *owner;
  Uint32 started,duration,last_elapsed;
  double from,to,from_editor,to_editor,phase,last_sample,from_composer;
} RFKeyboardMotion;

#ifdef RF_NOC_CLIENT
typedef enum { CACHE_READY, CACHE_PRESENT, CACHE_WAIT, CACHE_BLOCKED } RFCacheBoot;
#endif

typedef struct {
  SDL_Window *window;
  SDL_Renderer *renderer;
  RFFactory factory;
  Uint32 factory_start, factory_phase;
  int factory_moving, factory_reveal, room_transition;
  RFStore store;
#ifdef RF_NOC_CLIENT
  RFCacheBoot cache_boot;
  int cache_rc;
  Uint32 cache_due, cache_pressed;
  SDL_TouchID cache_touch;
  SDL_FingerID cache_finger;
  RFNocWorker *noc;
  Uint32 rec_poll;
#ifdef RF_HELM_MEDIA
  RFMediaStore *media_store;
  RFMediaSession *media_session;
  struct {
    int open, hidden, pressed, rate_open, rate_focus;
    Uint32 hide_at, last_tap, fade_tick;
    int fade_ms;
    int tap_x, tap_y;
    size_t index;
    RFMediaKey item, occurrence;
    int64_t scrub_ms;
  } player;
  RFMediaWorker *media_worker;
  RFMediaWorkerStatus media_status;
  RFMediaResult media_observation, media_player_error, media_session_error, media_open_error;
  RFMediaSurface media_surface;
  RFMediaKey media_playing, media_occurrence;
  RFMediaPlayback media_state;
  int64_t media_time, media_duration;
  double media_rate;
  int media_recent;
  char podcast_scope[65];
  int podcast_loading;
  unsigned media_flags;
  size_t media_index, media_count;
  int media_closing, media_mounted, media_foreground;
  uint64_t media_link_generation, media_ticket, video_ticket;
  MediaSyncInfo youtube_sync;
  Uint32 media_next_poll, media_last_pump, media_wake_event;
  int media_player_pending;
  int video_spinner;
  struct {
    RFMediaKey key;
    SDL_Texture *texture;
    unsigned last_frame;
    int pending,predicted;
  } media_art[RF_MEDIA_ARTWORK_SLOTS];
#endif
  struct RFListLoader *loader;
  unsigned next_generation;
  unsigned noc_revision, photo_revision, pack_revision;
  int photo_check;
  struct {
    int (*read)(char *,int);
    void (*write)(const char *,int);
    RFRoute target;
    char current[RF_URL_SIZE], buffer[RF_URL_SIZE];
    int pending, started;
    Uint32 since;
  } navigation;
  RFSyncStatus sync;
#endif
  int networked;
  SDL_Texture *draft_texture;
  sqlite3_int64 draft_texture_key;
  RFPresentation overlay;
  int sync_open, sync_level, sync_pressed;
  unsigned sync_details;
  SDL_Rect sync_frame;
#ifdef RF_IOS_ACCOUNT
  int edit_account;
#endif
  Uint32 sync_tick;
  const RFTheme *theme;
  /* Home, list, detail. `pane` is the context for one operation; outside
   * dispatch/draw/update it always points at the navigation leaf. */
  Pane panes[LAST_DEPTH + 1];
  Pane *pane, *mail_pending;
  int leaf;
  Pane *captured, *hovered, *text_pane, *resume_editor;
  /* Finger coordinates and native editors use the full drawable. Pane
   * drawing and hit tests use the content origin below viewport_top. */
  int viewport_w, viewport_h, viewport_top, width, height, multi, offset;
  /* Fractions of full viewport height, independent of Retina backing scale. */
  double keyboard_fraction, editor_fraction;
  RFKeyboardMotion keyboard;
  int mouse_x, mouse_y, down_x, down_offset, gesture;
  SDL_FingerID finger;
  int finger_active, sync_overflow;
  Uint32 touch_time;
  unsigned frame;
  int dirty, background;
  int fade, animate_feedback, slide_pending;
  Uint32 fade_started, enter_started, motion_sampled;
  char outcome_buf[96];
#ifdef RF_NOC_CLIENT
  RFNocReport outcome_report;
#endif
  Ghost ghost;
  int slide, dir, entering;
  int strip_from, strip_shift, panel_gap, push_distance;
  unsigned enter_ms;
  RFUIContext ui;
  /* Bounded artwork cache; decoded RGBA arrives from the NOC worker. */
  SDL_Texture *media_tex[MEDIA_CACHE];
  char media_key[MEDIA_CACHE][MEDIA_KEY_SIZE];
  int media_w[MEDIA_CACHE], media_h[MEDIA_CACHE];
  unsigned media_tick[MEDIA_CACHE];
  unsigned media_clock;
  size_t preview_budget;
  unsigned photo_samples;
  char failed_media[FAILED_MEDIA_CACHE][MEDIA_KEY_SIZE];
  unsigned failed_next;
#ifdef RF_NOC_CLIENT
  int64_t media_photo_source[MEDIA_CACHE], failed_photo_source[FAILED_MEDIA_CACHE];
#endif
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

static int depth_of(const App *app,const Pane *p) { return (int)(p-app->panes); }

static void ghost_clear(Ghost *g)
{
  g->view = (View){ 0 }; /* Storage is reused; the next capture overwrites its slice. */
}

static void cancel_navigation_motion(App *app)
{
  app->slide = app->slide_pending = app->entering = 0;
  app->strip_from = app->strip_shift = app->panel_gap = 0;
  ghost_clear(&app->ghost);
}

/* Width is drawable content only. The strip owns the gap between panes. */
static int pane_stride(const App *app)
{
  return app->width + PANE_DIVIDER;
}

static int pane_x(const App *app, int depth)
{
  if (!app->multi) return app->slide && depth == app->leaf ? app->panel_gap : 0;
  int center = app->leaf == HOME ? (app->viewport_w - app->width)/2 : 0;
  return center + app->strip_shift + depth * pane_stride(app) - app->offset +
    (depth == app->leaf ? app->panel_gap : 0);
}

static Pane *pane_at(App *app, int x)
{
  if (x < 0 || x >= app->viewport_w) return NULL;
  if (!app->multi) return x >= pane_x(app,app->leaf) ? &app->panes[app->leaf] : NULL;
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    int left = pane_x(app, i);
    if (x >= left && x < left + app->width) return &app->panes[i];
  }
  return NULL;
}

static int strip_width(const App *app)
{
  return app->multi ? (int)app->leaf * pane_stride(app) + app->width : app->viewport_w;
}

static void pan_to(App *app, int offset)
{
  int max = strip_width(app) - app->viewport_w;
  if (max < 0) max = 0;
  if (offset < 0) offset = 0;
  if (offset > max) offset = max;
  if (offset != app->offset) {
    /* Direct strip navigation takes over from an in-flight transition. */
    if (app->multi) cancel_navigation_motion(app);
    app->offset = offset;
    app->dirty = 1;
  }
}

static void reveal_leaf(App *app)
{
  pan_to(app, strip_width(app) - app->viewport_w);
}

static int draft_flush(App *app);
static int draft_limit(const Pane *p) { return p && p->goal_open ? RF_GOAL_LIMIT : TEXT_LIMIT; }

#ifndef RF_PLATFORM_EDITOR
/* Linux smoke preview only. Shipping targets supply complete drafts. */
static void host_append(App *app, const char *text)
{
  Pane *p = app->pane;
  size_t used = strlen(p->draft), n = strlen(text);
  if (used + n <= (size_t)draft_limit(p)) {
    memcpy(p->draft + used, text, n + 1);
    draft_flush(app);
  } else p->notice = "Draft full";
  p->composing = 0;
  app->dirty = 1;
}
#endif

static int floor_list(const Pane *p)
{ return p->screen == LIST && p->module == RF_FLOOR && p->workspace==CHAT_LIST; }

static Pane *list_owner(App *app)
{
  return &app->panes[app->leaf>=WORKSPACE_DEPTH && app->panes[LIST].workspace==FLOOR_MENU ? WORKSPACE_DEPTH : LIST];
}

static int floor_chat(const Pane *p)
{ return p->screen==DETAIL && p->workspace==CHAT_LIST && p->module==RF_FLOOR && p->session_detail; }

static int mail_writable(const App *app,const Pane *p)
{ return app->networked && p->workspace==MAIL_READ && p->mail.local && !p->mail.query.thread; }

static int has_composer(const Pane *p)
{ return p->mail.draft || p->screen == DETAIL || p->goal_open; }

/* Read only the single standalone selection, never a previous picker cell. */
static int compose_stamp(const Pane *p,RFSendArt *art)
{
  RFArtCollect items={0};
  if (!p->artwork[0] || rf_artwork_walk(p->artwork,rf_art_collect,&items) || items.n!=1) return 0;
  const RFArtworkPart *part=items.parts;
  if (part->has_at || part->plen>=sizeof art->pack || part->alen>=sizeof art->asset ||
      !rf_art_pack_ok(part->pack,part->plen) || !rf_art_asset_ok(part->asset,part->alen)) return 0;
  memcpy(art->pack,part->pack,part->plen); art->pack[part->plen]=0;
  memcpy(art->asset,part->asset,part->alen); art->asset[part->alen]=0;
  return 1;
}

static void stop_text(App *app)
{
#ifdef __IPHONEOS__
  rf_ios_editor_close();
#endif
  if (app->text_pane) {
    app->text_pane->writing = 0;
    app->text_pane->composing = 0;
    app->text_pane = NULL;
  }
  SDL_StopTextInput();
}

#ifndef RF_PLATFORM_EDITOR
static void place_text_input(const App *app, SDL_Rect box)
{
  int w = 0, h = 0;
  SDL_GetWindowSize(app->window, &w, &h);
  box.x += pane_x(app, depth_of(app,app->text_pane));
  SDL_Rect ime = { (int)((double)box.x * w / app->viewport_w),
                   (int)((double)box.y * h / app->height),
                   (int)((double)box.w * w / app->viewport_w),
                   (int)((double)box.h * h / app->height) };
  SDL_SetTextInputRect(&ime);
}
#endif

static void suspend_editor(App *app)
{
  if (!app->text_pane) return;
  if (!app->text_pane->composing) app->resume_editor=app->text_pane;
  stop_text(app);
}

static void start_text(App *app, SDL_Rect box)
{
  app->resume_editor=NULL;
  if (app->text_pane != app->pane) stop_text(app);
  app->text_pane = app->pane;
  app->pane->composer.measured_width=-1;
#ifdef RF_PLATFORM_EDITOR
  (void)box;
#ifdef __IPHONEOS__
  /* UIKit owns the keyboard, including editor layout and selection. */
  SDL_Rect zero = {0};
  SDL_SetTextInputRect(&zero);
#endif
  app->dirty = 1;
#else
  place_text_input(app, box);
  SDL_StartTextInput();
#endif
}

static const char *module_name(RFModule module)
{
  return module == RF_BUNK ? "BUNK" : module == RF_REC ? "REC" : module == RF_MESS ? "MESS" : "FLOOR";
}

static void destroy_texture(SDL_Texture *texture)
{
  if (texture) SDL_DestroyTexture(texture);
}

#ifdef RF_HELM_MEDIA
static void media_forget_art(App *app);
#endif
static void release_textures(App *app)
{
#ifdef RF_HELM_MEDIA
  media_forget_art(app);
#endif
  for (int i=0;i<=app->leaf;i++) {
    Pane *p=&app->panes[i];
    if (!p->mail.image) continue;
    destroy_texture(p->mail.image); p->mail.image=NULL;
    p->zoom=(RFPhotoZoom){0};
  }
  destroy_texture(app->draft_texture);
  app->draft_texture=NULL; app->draft_texture_key=0;
  rf_factory_clear(&app->factory);
  rf_ui_purge(&app->ui);
  for (int i = 0; i < MEDIA_CACHE; ++i) {
    destroy_texture(app->media_tex[i]); app->media_tex[i] = NULL;
#ifdef RF_NOC_CLIENT
    app->media_photo_source[i] = 0;
#endif
  }
  for (int i = 0; i < PICKER_MEDIA_CACHE; ++i) {
    destroy_texture(app->picker_tex[i]); app->picker_tex[i] = NULL;
  }
}

#ifdef RF_NOC_CLIENT
#ifdef RF_BENCH_ARTWORK
#include "../tests/bench_art_cost.h"
#else
#define art_create SDL_CreateTexture
#define art_upload SDL_UpdateTexture
#define art_evict SDL_DestroyTexture
#endif
/* Partition the byte budget so opening a picker cannot evict chat art. */
static int texture_slot(SDL_Texture **textures, const unsigned *ticks, const int *widths,
                        const int *heights, int count, int w, int h, size_t budget)
{
  size_t used = (size_t)w * h * 4;
  if (used > budget) return -1;
  int slot = -1;
  for (int i = 0; i < count; ++i) {
    if (!textures[i]) slot = i;
    else used += (size_t)widths[i] * heights[i] * 4;
  }
  while (slot < 0 || used > budget) {
    int oldest = -1;
    for (int i = 0; i < count; ++i)
      if (textures[i] && (oldest < 0 || ticks[i] < ticks[oldest])) oldest = i;
    if (oldest < 0) return -1;
    slot = oldest;
    used -= (size_t)widths[slot] * heights[slot] * 4;
    art_evict(textures[slot]); textures[slot] = NULL;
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

static int media_upload(App *app, const char *key, unsigned char *rgba, int w, int h, int slot)
{
  if (slot < 0) { free(rgba); return -1; }
  SDL_Texture *tex = art_create(app->renderer, SDL_PIXELFORMAT_ABGR8888,
                                 SDL_TEXTUREACCESS_STATIC, w, h);
  int ok = tex && art_upload(tex, NULL, rgba, (size_t)w * 4) == 0;
  free(rgba);
  if (!ok) {
    boot("media: upload failed: %s\n", SDL_GetError());
    destroy_texture(tex);
    return -1;
  }
#ifdef RF_TRACE_FRAMES
  boot("media: uploaded %dx%d\n", w, h);
#endif
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
  destroy_texture(app->media_tex[slot]);
  app->media_tex[slot] = tex;
  app->dirty = 1;
  (void)snprintf(app->media_key[slot], sizeof app->media_key[0], "%s", key);
  app->media_w[slot] = w;
  app->media_h[slot] = h;
  app->media_tick[slot] = ++app->media_clock;
  app->media_photo_source[slot] = 0;
  return slot;
}

static int media_cache_put(App *app, const char *key, unsigned char *rgba, int w, int h)
{
  int slot = texture_slot(app->media_tex, app->media_tick, app->media_w, app->media_h,
                          MEDIA_PREVIEWS, w, h, SDL_max(app->preview_budget,RF_TEXTURE_BYTES/2));
  return media_upload(app,key,rgba,w,h,slot);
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
                          PICKER_MEDIA_CACHE, w, h, RF_TEXTURE_BYTES/2);
  if (slot < 0) { free(rgba); return; }
  SDL_Texture *tex = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_ABGR8888,
                                       SDL_TEXTUREACCESS_STATIC, w, h);
  if (!tex) { free(rgba); return; }
  SDL_UpdateTexture(tex, NULL, rgba, (size_t)w * 4);
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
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

static const char *pack_target(const Pane *pane, const char *room)
{
  return pane->pack_scope[0] && !strcmp(pane->thread, room) ? pane->pack_scope : room;
}

#ifdef RF_NOC_CLIENT
typedef struct { App *app; const RFEntry *item; int index, left; } PfCtx;

static int pf_part(const RFPart *p, void *ctx)
{
  PfCtx *pc = ctx;
  if (p->kind == 'e' && p->avail) {
    if (!pc->left) return 1;
    --pc->left;
    pc->app->preview_budget += 4u * RF_PACK_EDGE * RF_PACK_EDGE;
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
static int media_failed(App *app, const char *key)
{
  for (int i = 0; i < FAILED_MEDIA_CACHE; ++i) if (!strcmp(app->failed_media[i], key)) return 1;
  return 0;
}

static void media_note_failure(App *app, const char *key, int64_t photo_source)
{
  unsigned i = app->failed_next++ % FAILED_MEDIA_CACHE;
  snprintf(app->failed_media[i], MEDIA_KEY_SIZE, "%s", key);
  app->failed_photo_source[i] = photo_source;
  app->dirty = 1;
}

static int pack_texture(App *app, const char *room, const char *pack, const char *asset, int fetch)
{
  room = pack_target(app->pane, room);
  char event[RF_PACK_MEDIA_EVENT_SIZE], key[MEDIA_KEY_SIZE];
  if (rf_pack_media_event_of(event, sizeof event, pack, asset) ||
      rf_media_key_of(key, sizeof key, room, event, 0)) return -1;
  int i = picker_cache_find(app, key);
  if (i < 0 && fetch && !media_failed(app, key))
    (void)rf_noc_worker_pack_media_request(app->noc, room, pack, asset);
  return i;
}

static int chat_art(const RFEntry *e);

static void prefetch_entries(App *app, RFRange visible)
{
  if (!app->networked || !app->noc) return;
  Pane *p = app->pane;
  RFSendArt stamp;
  if (p->can_queue && p->image_mode>=0 && compose_stamp(p,&stamp))
    pack_texture(app,p->thread,stamp.pack,stamp.asset,1);
  for (size_t i = 0; i < p->pending_n; ++i) {
    size_t row = (size_t)p->count + p->pending_n - 1 - i;
    if (row < visible.first || row >= visible.end) continue;
    const RFSend *send = &p->win_pending[i];
    for (size_t j = 0; j < send->art_n; ++j)
      pack_texture(app, p->thread, send->art[j].pack, send->art[j].asset, 1);
  }
  /* Count hits as well as misses. A stationary window must request a stable
   * set that fits both the slot and byte limits. Admit photos before emoji.
   * Only unusually tall windows need more than the normal 4 MiB LRU. */
  app->preview_budget = 0;
  PfCtx pc = {.app=app, .left=MEDIA_PREVIEWS};
  for (int parts=0; parts<2; ++parts) for (int i=0; i<p->win_n && pc.left; ++i) {
    size_t row = (size_t)(p->count - 1 - p->win_first - i);
    if (row < visible.first || row >= visible.end) continue;
    const RFEntry *item = &p->win_entries[i];
    if (!item->id[0] || item->redacted) continue;
    if (parts) {
      pc.item=item;
      pc.index=0;
      if (item->parts[0]) (void)rf_parts_walk(item->parts,pf_part,&pc);
    } else if (item->media_available && chat_art(item)) {
      --pc.left;
      app->preview_budget += 4u * RF_CHAT_EDGE * RF_CHAT_EDGE;
      char key[MEDIA_KEY_SIZE];
      if (!rf_media_key_of(key,sizeof key,p->thread,item->id,-1) &&
          media_cache_find(app,key)<0 && !media_failed(app,key))
        rf_noc_worker_media_request(app->noc,p->thread,item->id,-1);
    }
  }
}

static void picker_prefetch(App *app);
static void reap_media(App *app)
{
  if (!app->networked || !app->noc) return;
  char thread[RF_ID_SIZE], event[512], key[MEDIA_KEY_SIZE];
  int part, w, h;
  unsigned char *rgba = NULL;
  int64_t photo_source;
  RFPhotoTiming timing;
  while (rf_noc_worker_media_take(app->noc, thread, event, &part, &rgba,
                                  &w, &h, &photo_source, &timing)) {
    Uint32 taken=SDL_GetTicks();
    if (part == RF_PHOTO_FULL) {
      /* The previous viewer may have closed or changed while decoding. */
      Pane *viewer = &app->panes[app->leaf];
      if (!photo_source || strcmp(viewer->thread,thread) || strcmp(viewer->photo,event)) {
        free(rgba);
        continue;
      }
    }
    if (photo_source && !rf_asset_photos_live(&app->store, &photo_source, 1)) {
      free(rgba);
      continue;
    }
    if (rf_media_key_of(key, sizeof key, thread, event, part)) {
      free(rgba);
      continue;
    }
    /* Pack previews stay in their own bounded picker cache. */
    if (rf_pack_media_event_is(event)) {
      if (!rgba) media_note_failure(app, key, 0);
      else if (picker_cache_find(app, key) >= 0) free(rgba);
      else {
        picker_cache_put(app, key, rgba, w, h);
        if (app->pane->picker_view) picker_prefetch(app); /* refill the bounded request ring */
        app->dirty = 1; /* redraw the picker row with the fresh thumbnail */
      }
      continue;
    }
    if (!rgba) media_note_failure(app, key, photo_source);
    else if (media_cache_find(app, key) >= 0) free(rgba);
    else {
      Uint32 upload=SDL_GetTicks();
      int slot = part == RF_PHOTO_FULL ? media_upload(app,key,rgba,w,h,MEDIA_PREVIEWS) :
        media_cache_put(app,key,rgba,w,h);
      if (slot >= 0 && photo_source) {
        /* A bounded, identifier-free startup sample. SDL upload is submission,
         * not a GPU fence; never stall the renderer for diagnostics. */
        if (timing.cached && app->photo_samples<32) {
          Uint32 done=SDL_GetTicks();
          ++app->photo_samples;
          boot("photo-ms: %s queue=%u read=%u decode=%u resize=%u handoff=%u check=%u upload=%u total=%u\n",
               part==RF_PHOTO_FULL ? "viewer" : timing.thumbnail ? "thumbnail" : "preview",
               timing.started-timing.queued,
               timing.read-timing.started,timing.decoded-timing.read,timing.ready-timing.decoded,
               taken-timing.ready,upload-taken,done-upload,done-timing.queued);
        }
        app->media_photo_source[slot] = photo_source;
        for (int i = LIST; i <= app->leaf; ++i) {
          Pane *p = &app->panes[i];
          if (!p->photo_source && p->photo[0] && !strcmp(p->thread, thread) && !strcmp(p->photo, event))
            p->photo_source = photo_source;
        }
      }
    }
  }
}
#endif

static void fmt_age(char *out, size_t size, int64_t t)
{
  time_t now = time(NULL), stamp = (time_t)t;
  struct tm today, then;
  if (t <= 0 || !localtime_r(&now,&today) || !localtime_r(&stamp,&then)) return;
  const char *format = today.tm_year != then.tm_year ? "%Y-%m" :
                       today.tm_yday == then.tm_yday ? "%H:%M" : "%b %d";
  (void)strftime(out,size,format,&then);
}

static int pane_row_height(const Pane *p)
{
  if (p->module==RF_BUNK) return bunk_height(&p->bunk);
#ifdef RF_HELM_MEDIA
  if (p->workspace==REC_MEDIA && p->media_route==LINK_REC_PLAYLIST) return 86;
#endif
  return p->workspace==MAIL_READ || p->workspace==REC_READER ? MAIL_LINE_HEIGHT : p->screen==LIST ? RF_CELL_HEIGHT : CHAT_ESTIMATE;
}
static int row_height(const App *app) { return pane_row_height(app->pane); }
static int tools_visible(const App *app)
{
  return app->networked && app->pane->module == RF_FLOOR &&
    app->pane->screen == DETAIL && app->pane->session_detail;
}

static int floor_controls(const App *a)
{ return tools_visible(a) && a->pane->session_managed && !a->pane->request_only; }

static int detail_top(const App *app)
{ return NAV_BAR_H+(floor_controls(app) ? 48 : 0); }

static int chat_composer(const Pane *p)
{
  return p->screen==DETAIL && p->workspace==CHAT_LIST && !p->view_root[0] &&
    !p->goal_open && (p->module==RF_MESS || p->module==RF_FLOOR);
}

static int has_chat_bar(const App *app,const Pane *p)
{
  return !app->networked || p->can_queue || (p->module==RF_MESS && (p->photo_draft.allowed || p->photo_draft.key));
}

static int mess_actions(const App *app)
{
  const Pane *p=app->pane;
  return chat_composer(p) && p->module==RF_MESS && has_chat_bar(app,p);
}

enum { COMPOSE_GAP=4, COMPOSE_BUTTON=36, COMPOSE_PAIR=64,
       COMPOSE_BAR=COMPOSE_BUTTON+2*COMPOSE_GAP, COMPOSE_GROW=COMPOSE_PAIR+COMPOSE_GAP };
/* Match the native editing font, including the browser's .ime rule. */
#ifdef __EMSCRIPTEN__
#define COMPOSE_FONT 14
#else
#define COMPOSE_FONT 15
#endif

static int mess_grow(const App *app)
{
  /* Keep the full-size controls in a row when a short landscape viewport
   * cannot accommodate the stack and the last line of conversation. */
  return app->height-detail_top(app)>=COMPOSE_BAR+COMPOSE_GROW+28;
}

/* Additional actions below a composer, search field or mail thread button. */
static int toolbar_height(const App *app)
{
  const RFMailView *m=&app->pane->mail;
  if (app->networked && app->pane->workspace==MAIL_READ && (!m->status || m->query.thread))
    return m->draft ? RF_BAR_STEP : mail_writable(app,app->pane) ? RF_BAR_CAPTION_STEP : 0;
  return tools_visible(app) ? RF_BAR_HEIGHT : 0;
}

static int recipient_height(const App *app)
{
  const RFMailView *m=&app->pane->mail;
  return m->draft && !m->token[0] && m->field==MAIL_BODY ? 20 : 0;
}

static int composer_extra(const App *app)
{
  const Pane *p = app->pane;
  if (mess_actions(app)) return (int)round(p->composer.phase*COMPOSE_GROW);
  /* Resigning the native editor must not collapse its SDL plate early. */
  if (p->goal_open || !has_composer(p) || (!p->writing && app->keyboard.owner!=p)) return 0;
  if (app->editor_fraction > 0 && app->height < app->viewport_h - app->viewport_top) {
    int preferred = (int)(app->editor_fraction * app->viewport_h + 0.5);
    int compact=chat_composer(p) ? COMPOSE_BUTTON : 35;
    int bar=chat_composer(p) ? COMPOSE_BAR : RF_BAR_HEIGHT;
    return (int)fmax(0, fmin(preferred - compact, app->height - bar - recipient_height(app) - toolbar_height(app) - 48));
  }
#ifdef __IPHONEOS__
  return 0; /* Wait for UIKit's frame before shrinking the timeline. */
#else
  return p->composing || strchr(p->draft, '\n') ||
    strlen(p->draft) > (size_t)(app->width - 143)/16 ? 42 : 0;
#endif
}

static int footer_top(const App *app)
{
  const Pane *p=app->pane;
  if (p->screen==HOME || p->module==RF_BUNK || (!app->networked && p->screen==LIST)) return app->height;
  if (app->pane->module==RF_REC && app->pane->screen==LIST) {
    int actions=app->pane->workspace==REC_READER ||
      app->pane->workspace==REC_ITEMS;
    int extra=0;
#ifdef RF_HELM_MEDIA
    if (app->pane->workspace==REC_READER && app->pane->rec.podcast)
      extra=RF_BAR_STEP;
#endif
    return app->height-(actions ? RF_BAR_HEIGHT+extra : 0);
  }
  if (app->networked) {
    if (floor_list(p)) return app->height-RF_BAR_HEIGHT;
    if (p->workspace==FLOOR_MENU || p->workspace==MESS_MENU ||
        (p->workspace>=MAIL_ACCOUNTS && p->workspace<MAIL_READ) ||
        (p->workspace==MAIL_READ && p->mail.status && !p->mail.query.thread)) return app->height;
    if (p->screen==DETAIL && (p->view_root[0] || !has_chat_bar(app,p)))
      return app->height-toolbar_height(app);
    if (p->screen==LIST && p->workspace==CHAT_LIST && p->module==RF_MESS) return app->height;
  }
  int foot=chat_composer(p) ? COMPOSE_BAR : RF_BAR_HEIGHT;
  return app->height - foot - recipient_height(app) - toolbar_height(app) - composer_extra(app);
}

static int area_height(const App *app)
{ return (int)fmax(0, footer_top(app) - detail_top(app)); }

/* NOC-connected FLOOR lists render the session run model instead of raw threads. */
static int sessions_mode(const App *app)
{
  return floor_list(app->pane) && app->networked;
}

static int subscription_hint(const Pane *p)
{ return p->module==RF_REC && p->workspace==REC_SOURCES && p->rec.status[0]; }

static int list_top(const App *app)
{
  if (subscription_hint(app->pane)) return NAV_BAR_H+44;
  if (app->pane->module==RF_BUNK) return bunk_top(&app->pane->bunk,app->height);
  if (app->pane->screen == DETAIL) return detail_top(app);
  return NAV_BAR_H;
}
static int list_height(const App *app)
{
  return (int)fmax(0, footer_top(app) - list_top(app));
}
/* Non-chat toolbars share both outer edges, including on odd-width panes. */
static SDL_Rect toolbar_box(const App *app)
{ return rf_bar_row(app->width,app->height-RF_BAR_HEIGHT); }

// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
static SDL_Rect chip_box(const App *app, int i)
{
  return rf_bar_slot(toolbar_box(app),i,4);
}
static SDL_Rect search_box(const App *app)
{
  if (sessions_mode(app)) return rf_bar_search_field(toolbar_box(app));
  SDL_Rect row = toolbar_box(app);
  return (SDL_Rect){ row.x, footer_top(app) + recipient_height(app) + 8, row.w, 35 };
}
static size_t total_rows(const App *app)
{
  return app->pane->screen == DETAIL
    ? (size_t)(app->pane->count + (long)app->pane->pending_n) : (size_t)app->pane->count;
}

/* Keep input's destination even if a REC page is late or from a newer
 * projection. Paint and hit-test only within the prepared window until a
 * compatible page arrives or resting preparation catches up. */
static double list_display_pos(const App *a)
{
  const Pane *p=a->pane;
#ifdef RF_NOC_CLIENT
  const RFRecView *v=&p->rec;
  if (p->module==RF_REC && (p->workspace==REC_ITEMS || p->workspace==REC_SOURCES) && v->n) {
    int end=v->first+v->n;
    double pos=p->lv.pos;
    /* Leave the same leading/trailing guard rows as rf_visible(), without
     * restricting overscroll at either real end of the collection. */
    if (end<p->count) pos=fmin(pos,fmax(0.,(end-1.)*RF_CELL_HEIGHT-list_height(a)));
    if (v->first) pos=fmax(pos,(v->first+1.)*RF_CELL_HEIGHT);
    return pos;
  }
#endif
  return p->lv.pos;
}

static const RFListView *list_presented(const App *a,RFListView *scratch)
{
  const RFListView *view=&a->pane->lv;
  double pos=list_display_pos(a);
  const ChatMotion *m=&a->pane->motion;
  if (pos==view->pos && !m->shift && !m->gap && !m->closing) return view;
  *scratch=*view;
  scratch->pos=pos;
  if (m->active) chat_present(m,scratch,area_height(a));
  return scratch;
}

static SDL_Rect back_box(void) { return (SDL_Rect){ 0, 0, NAV_BAR_H, NAV_BAR_H }; }
static SDL_Rect header_icon(const App *app, int slot)
{ return (SDL_Rect){ app->width - 54 - slot*46, 0, 44, NAV_BAR_H }; }
static int room_count(const App *app)
{
  if (!app->networked) return 2;
#ifdef RF_NOC_CLIENT
  if (!rf_noc_bunk_eligible(app->noc)) return RF_ROOM_BUNK;
#endif
  return RF_ROOM_COUNT;
}
static SDL_Rect card_box(const App *app, int i)
{
  int top = app->height < 560 ? 65 : 100;
  int end=footer_top(app)-8;
  if (app->networked) {
    int span=end-top+6;
    int rooms=room_count(app);
    int y=top+span*i/rooms;
    return (SDL_Rect){14,y,app->width-28,top+span*(i+1)/rooms-6-y};
  }
  int mid = app->height / 2;
  int y = i ? mid + 3 : top;
  int bottom = i ? end : mid - 3;
  return (SDL_Rect){ 14, y, app->width - 28, bottom - y };
}
enum { SEND_WIDTH = 83, SEND_GAP = 8 };
enum { ELEM_NEW_GOAL=90, ELEM_GOAL_CANCEL, ELEM_GOAL_PREV, ELEM_GOAL_NEXT, ELEM_GOAL_DONE,
       ELEM_ROOT, ELEM_PRIORITY, ELEM_BOUND, ELEM_ROOT_OPTION=100, ELEM_LEVEL=150 };
#include "goal_form.h"
#include "composer_layout.h"
static SDL_Rect composer_box(const App *app)
{
  if (app->pane->goal_open) return goal_layout(app).field;
  if (chat_composer(app->pane)) return composer_layout(app).field;
  SDL_Rect field = search_box(app);
  field.w -= SEND_WIDTH + SEND_GAP;
  field.h += composer_extra(app);
  return field;
}
static SDL_Rect queue_box(const App *app)
{
  if (app->pane->goal_open) return goal_layout(app).submit;
  if (chat_composer(app->pane)) return composer_layout(app).send;
  SDL_Rect field=composer_box(app);
  int h = app->editor_fraction > 0 ? (int)fmax(35, field.h / 2) : 35;
  return (SDL_Rect){field.x+field.w+SEND_GAP,field.y+field.h-h,SEND_WIDTH,h};
}
enum { ELEM_PHOTO_FIT=2030 };
#include "presentation.h"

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
  ELEM_FINISH, ELEM_MESS, ELEM_FLOOR, ELEM_MESS_READ,
  ELEM_VIEW, ELEM_FIND, ELEM_SEARCH, ELEM_CLEAR_SEARCH,
  ELEM_LIST_DISMISS, ELEM_SORT_OPTION, ELEM_SHOW_OPTION=ELEM_SORT_OPTION+2,
  ELEM_TOOL0 = 1024, ELEM_STATCLOSE = 1030, ELEM_REPLYCLOSE = 1031,
  /* LINE pack and asset rows use ELEM_ROWS + the visible row index.
   * ELEM_PICKERCLEAR reuses the open-button box: while a sticker is attached
   * it clears the selection instead of opening the picker. */
  ELEM_HEADING = 1035, ELEM_PICKER = 1036, ELEM_PICKERCLOSE = 1037, ELEM_STICKER_TAB = 1038,
  ELEM_EMOJI_TAB = 1039, ELEM_PICKERCLEAR = 1040,
  ELEM_THREADOPEN = 1041, ELEM_CLOSE_TEXT = 1044, ELEM_QUOTE,
  ELEM_ORDER, ELEM_TIER, ELEM_TIER1 = 1049, ELEM_TIER2, ELEM_TIER3, ELEM_TIER4,
  ELEM_MORE, ELEM_AGENTS, ELEM_MENU_CLOSE, ELEM_SINGLE, ELEM_COMBINED,
  ELEM_GRAB, ELEM_KEEP, ELEM_CANCEL_GOAL, ELEM_PHOTO_DONE,
  ELEM_QUOTE_TEXT, ELEM_MAIL_THREAD, ELEM_MAIL_PREV, ELEM_MAIL_NEXT,
  ELEM_SEND_RETRY, ELEM_SEND_DELETE, ELEM_SEND_CANCEL,
  ELEM_MAIL_DELETE=1080, ELEM_MAIL_ARCHIVE, ELEM_MAIL_REPLY, ELEM_MAIL_FORWARD, ELEM_MAIL_READ,
  ELEM_MAIL_CANCEL, ELEM_MAIL_CONFIRM, ELEM_MAIL_REVIEW, ELEM_MAIL_FIELD,
  ELEM_SYNC=ELEM_MAIL_FIELD+MAIL_FIELDS, ELEM_SYNC_CLOSE, ELEM_ACCOUNT,
  ELEM_TIMELINE=1096,
  ELEM_BUCKET = 1100, ELEM_STATS_TAB=1120, ELEM_STATS_SORT=1124, ELEM_COVERAGE=1130,
  ELEM_SPAN = 1140, ELEM_MEMBER = 1200, ELEM_AGENT = 1300,
  ELEM_REC=1600, ELEM_REC_READ, ELEM_REC_ORIGINAL, ELEM_REC_UNREAD,
  ELEM_POD_PLAY, ELEM_POD_DOWNLOAD,
  ELEM_MEDIA_NOW, ELEM_MEDIA_SEEK, ELEM_PLAYER_AUDIO, ELEM_PLAYER_SCALE, ELEM_PLAYER_DONE,
  ELEM_PLAYER_PREV, ELEM_PLAYER_NEXT, ELEM_PLAYER_TOGGLE, ELEM_PLAYER_VIDEO,
  ELEM_PLAYER_RATE, ELEM_VIDEO_DISMISS, ELEM_VIDEO_CONFIRM, ELEM_VIDEO_DELETE,
  ELEM_SYNC_CONTENT=1680, ELEM_SYNC_DOWNLOADS, ELEM_SYNC_OUTBOX, ELEM_SYNC_PROVIDER,
  ELEM_PLAYER_RATE_OPTION = 1700,
  ELEM_F_DETAILS=1800,ELEM_F_TOTALS=1802,ELEM_F_RESPONSES,ELEM_F_DONE,
  ELEM_F_READ,ELEM_F_KEEP,ELEM_F_CONFIRM,ELEM_F_ERRORS,ELEM_F_USAGE,
  ELEM_F_TAB=1820,ELEM_F_ROW=1840,ELEM_FLAGS=1920,
  ELEM_ATTACH=1990,ELEM_REMOVE_IMAGE,ELEM_REVIEW_IMAGE,ELEM_LIBRARY,ELEM_FILE,ELEM_IMAGE_CANCEL,ELEM_IMAGE_CONFIRM,
  ELEM_FILE_PREV=2031, ELEM_FILE_NEXT,
  ELEM_ROWS = 2048, /* Variable-length row range follows fixed IDs. */
  ELEM_STATUS_BASE = 1<<28 /* Distinct from row taps, even during scrolling. */
} Elem;

static int room_element(int room)
{ return room==RF_ROOM_BUNK ? ELEM_BUNK : room==RF_ROOM_REC ? ELEM_REC : room==RF_ROOM_FLOOR ? ELEM_FLOOR : ELEM_MESS; }
static int module_room(RFModule module)
{ return module==RF_BUNK ? RF_ROOM_BUNK : module==RF_REC ? RF_ROOM_REC : module==RF_FLOOR ? RF_ROOM_FLOOR : RF_ROOM_MESS; }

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
  return rc->view ? pane_row_height(&rc->app->panes[rc->view->depth]) : row_height(rc->app);
}

static RFRowSource row_source(const App *app)
{
  if (app->pane->screen == HOME || app->pane->workspace != CHAT_LIST) return (RFRowSource){ 0 };
  if (sessions_mode(app)) return (RFRowSource){ .kind = RF_ROWS_SESSIONS,
    .n = (int)app->pane->smodel.count, .units = app->pane->smodel.units };
  if (app->pane->screen == LIST) return (RFRowSource){ .kind = RF_ROWS_THREADS,
    .first = app->pane->win_first, .n = app->pane->win_n, .threads = app->pane->win_threads };
  return (RFRowSource){ .kind = RF_ROWS_ENTRIES, .first = app->pane->win_first,
    .n = app->pane->win_n, .entries = app->pane->win_entries, .pending = app->pane->win_pending,
    .pending_n = app->pane->pending_n };
}

static int group_view(const Pane *p)
{ return p->session_detail && p->session_managed && !p->request_only; }

static long reading_position(App *app, const char *id)
{
  Pane *p = app->pane;
  return group_view(p) ? rf_group_position(&app->store,&p->timeline,p->thread,id) :
    rf_store_position(&app->store,p->module,p->thread,p->view_root,id,p->newest);
}

static void chat_clear(Pane *p);
static void chat_measure(App *app, int area, int kept);
static int chat_keep_overlap(Pane *p, int first, int n);
static void refresh_visible_detail(App *app);
static int document_revalidate(App *app);
#ifdef RF_NOC_CLIENT
static void rec_prepare(App *app);
static void bunk_prepare(App *app);
typedef struct RFListLoader RFListLoader;
#include "list_prefetch.h"
#endif

static int entry_page(App *app,long first,RFEntry *rows,size_t limit,size_t *got)
{
  Pane *p=app->pane;
  if (p->view_root[0])
    return rf_store_thread_replies_at(&app->store,p->module,p->thread,p->view_root,first,rows,limit,got);
  if (group_view(p))
    return rf_group_window(&app->store,&p->timeline,p->thread,first,rows,limit,got);
  return rf_store_entries_ordered(&app->store,p->module,p->thread,first,rows,limit,got,p->newest);
}

/* The older neighbor supplies the day and sender at the page edge, but
 * doesn't need a layout, reaction lookup, media prefetch or hit target. */
static int chat_page(App *app,long first,int need,int mess,size_t *got,int *older)
{
  Pane *p=app->pane;
  int rc=entry_page(app,first,p->win_entries,(size_t)(need+(mess && need<WIN_ROWS)),got);
  if (rc!=SQLITE_OK || !mess) return rc;
  if (*got>(size_t)need) {
    --*got;
    *older=1;
  } else if (*got==WIN_ROWS && first+need<p->count) {
    size_t n=0;
    rc=entry_page(app,first+need,p->win_entries+need,1,&n);
    *older=n>0;
  }
  return rc;
}

/* Resolving estimates can expose more rows on either side. Repair from
 * measured pixel coverage, budgeting missing pixels at the minimum height.
 * On the intentionally tight cold pages also leave a date predecessor. */
static RFRange floor_refill_coverage(const Pane *p,int area,int cold)
{
  const RFListView *v=&p->lv;
  int top=rf_list_y(v,v->first,CHAT_ESTIMATE);
  int bottom=rf_list_y(v,v->first+v->measured,CHAT_ESTIMATE);
  int older=(int)ceil(fmax(0,top-v->pos)/CHAT_MIN_HEIGHT);
  if (cold && v->pos<rf_list_y(v,v->first+1,CHAT_ESTIMATE)) ++older;
  int newer=v->pos+area>=bottom ? 1+(int)((v->pos+area-bottom)/CHAT_MIN_HEIGHT) : 0;
  long first=SDL_max(0,p->win_first-newer);
  long end=SDL_min(p->count,p->win_first+p->win_n+older);
  if (end-first>WIN_ROWS) {
    /* Prefer the visible rows to overscan from the page being repaired. */
    RFRange visible=rf_list_range(v,area,CHAT_ESTIMATE,(size_t)p->count+p->pending_n);
    if (!newer) first=p->count-(long)SDL_min(visible.end,(size_t)p->count);
    if (!older) end=p->count-(long)SDL_min(visible.first,(size_t)p->count);
    first=SDL_max(first,end-WIN_ROWS);
  }
  return (RFRange){(size_t)first,(size_t)end};
}

/* Preparation runs after input and physics, never during a draw. */
static void prepare_window(App *app)
{
#ifdef RF_NOC_CLIENT
  if (app->pane->module==RF_BUNK) { bunk_prepare(app); return; }
  if (app->pane->module==RF_REC && app->pane->screen==LIST) { rec_prepare(app); return; }
#endif
  int repair_need=0,retry=1;
  long repair_first=0;
  RFRowSource source;
refill:
  source = row_source(app);
  if (source.kind != RF_ROWS_THREADS && source.kind != RF_ROWS_ENTRIES) return;
  int area = app->pane->screen == LIST ? list_height(app) : area_height(app);
  Pane *p=app->pane;
  int chat = source.kind == RF_ROWS_ENTRIES && (p->module == RF_MESS || p->session_detail);
  int mess=chat && p->module==RF_MESS, floor=floor_chat(p);
  RFStoreVersion version=floor ? rf_store_floor_version(&app->store) : (RFStoreVersion){0};
  int literal=floor && p->reader.text && p->reader.version.kind && !p->reader.selection[0];
  if (floor && (!rf_store_same_version(p->chat_version,version) ||
                (literal && !rf_store_same_version(p->reader.version,version)))) {
    /* Worker revisions can be deferred during a drag or arrive after the
     * commit. The stamp covers the count even when the window is empty. */
    refresh_visible_detail(app);
    version=p->chat_version;
    source=row_source(app);
    repair_need=0;
  } else if (floor && p->reader.selection[0] && !rf_store_same_version(p->reader.version,version)) {
    document_revalidate(app);
  }
  RFRange visible = rf_list_range(&app->pane->lv, area, row_height(app), total_rows(app));
  RFRange span = rf_rows_span(source.kind, (size_t)app->pane->count, visible);
#ifdef RF_NOC_CLIENT
  if (source.kind==RF_ROWS_THREADS && app->pane->module==RF_MESS && prefetch_page(app,span,0)) return;
#endif
  if (chat && span.first >= span.end) span = (RFRange){0, app->pane->count ? 1 : 0};
  if (span.first >= span.end || (!repair_need && (!floor || p->chat_width==app->width) &&
                                 rf_rows_slot(source, (long)span.first) >= 0 &&
                                 rf_rows_slot(source, (long)span.end - 1) >= 0)) {
    if (chat && (p->chat_width != app->width || (!p->win_n && p->lv.measured != (int)p->pending_n))) {
      if (!floor) p->chat_version=(RFStoreVersion){0};
      chat_measure(app, area, 0);
    }
    return;
  }
  /* Leave room for estimated rows to resolve to short bubbles without
   * eagerly shaping two dozen extra documents per edge. */
  int extra=area/CHAT_MIN_HEIGHT-area/CHAT_ESTIMATE+3;
  int max_over=chat ? SDL_min(WIN_OVER,SDL_max(floor ? 10 : 6,extra)) : WIN_OVER;
  int cold_rows=area/(CHAT_ESTIMATE+RF_MD_LINE)+2;
  /* Authored cards can fill the cold pinned tail in fewer rows than the
   * scroll estimate. Don't turn the first drag into a full overscan batch;
   * keep the normal window for sustained scrolling. */
  int first_refill=floor && p->win_n && !p->win_first && p->win_n<=cold_rows;
  if (first_refill) max_over=SDL_min(max_over,3);
  int visible_rows = (int)(span.end - span.first);
  int over = visible_rows >= WIN_ROWS ? 0 : SDL_min(max_over,(WIN_ROWS-visible_rows)/2);
  int tight=floor && !repair_need && !p->lv.measured && !p->down && !p->reader.text &&
    !p->pending_n && !span.first && span.end<(size_t)p->count &&
    p->lv.pos>=rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-area-2;
  int newer=over, older_margin=over;
  if (floor && !first_refill && p->win_n) {
    size_t start=(size_t)p->win_first, end=start+(size_t)p->win_n;
    /* A one-sided miss is a scroll frontier, not a disjoint jump. Put
     * more of the same overscan budget ahead, leaving a reversal buffer. */
    /* Cap the shift so the taller phone transcript stays within the
     * 16-card refill budget even when two new rows enter together. */
    int bias=SDL_min(over/2,4);
    if (span.first>=start && span.first<end && span.end>end) {
      older_margin+=bias;
      newer-=bias;
    } else if (span.first<start && span.end>start && span.end<=end) {
      newer+=bias;
      older_margin-=bias;
    }
  }
  long want = SDL_max(0,(long)span.first-newer);
  int padding=floor ? older_margin+(int)(span.first-(size_t)want) : 2*over;
  int need = tight ? SDL_min(visible_rows,cold_rows) : visible_rows+padding;
  if (repair_need) { want=repair_first; need=repair_need; }
  if (need > WIN_ROWS || source.kind==RF_ROWS_THREADS) need = WIN_ROWS;
  size_t got = 0;
  int older=0;
  if (mess) version=rf_store_version(&app->store);
#ifdef RF_BENCHMARK
  Uint64 began = SDL_GetPerformanceCounter();
#endif
  int rc2 = app->pane->screen == LIST ?
    (app->pane->service[0] ?
      rf_store_threads_at_service(&app->store, app->pane->module, app->pane->service, want,
                                  app->pane->win_threads, (size_t)need, &got) :
      rf_store_threads_at(&app->store, app->pane->module, want,
                          app->pane->win_threads, (size_t)need, &got)) :
    chat_page(app,want,need,mess,&got,&older);
#ifdef RF_BENCHMARK
  app->bench.sql += SDL_GetPerformanceCounter() - began;
  ++app->bench.fetches;
#endif
  static const char window_error[]="Local database error";
  if (rc2 == SQLITE_OK) {
    if (p->notice==window_error) p->notice=NULL;
    /* A worker can commit while the page is being fetched. Check the
     * connection on both sides before carrying old layouts to new slots. */
    int kept=chat && p->win_n && p->chat_width==app->width &&
      rf_store_same_version(p->chat_version,version) &&
      (floor || rf_store_same_version(version,rf_store_version(&app->store))) &&
      chat_keep_overlap(p,(int)want,(int)got);
    p->win_first=(int)want;
    p->win_n=(int)got;
    p->win_older=older;
    p->chat_version=version;
    if (chat) {
      if (p->pressed>=ELEM_FLAGS && p->pressed<ELEM_FLAGS+WIN_ROWS) p->pressed=ELEM_NONE;
      rf_chat_flags(&app->store,p->module,p->thread,p->view_root,p->win_entries,got,p->flags);
      if (floor) {
        char token[44];
        if (!rf_chat_read_token(&app->store,p->thread,token)) token[0]=0;
        if (p->pressed==ELEM_TOOL0 && strcmp(p->read_token,token)) p->pressed=ELEM_NONE;
        strcpy(p->read_token,token);
      }
      if (mess && !p->view_root[0])
        rf_store_mess_reactions(&app->store,p->thread,p->win_entries,got,p->reactions);
      else memset(p->reactions,0,got*sizeof *p->reactions);
      RFListView prior;
      if (floor) prior=p->lv;
      chat_measure(app, area, kept);
      if (floor && !rf_store_same_version(version,rf_store_floor_version(&app->store))) {
        /* Entries, piece sets and carried layouts must describe the same
         * projection. A worker commit can land between those reads. */
        p->lv=prior;
        p->win_n=p->win_older=0;
        p->chat_version=(RFStoreVersion){0};
        chat_clear(p);
        repair_need=0;
        if (retry--) {
          refresh_visible_detail(app);
          goto refill;
        }
        p->notice=window_error;
      } else if (floor && !repair_need && p->lv.measured) {
        RFRange cover=floor_refill_coverage(p,area,tight || first_refill);
        if (cover.first<(size_t)p->win_first || cover.end>(size_t)(p->win_first+p->win_n)) {
          repair_first=(long)cover.first;
          repair_need=(int)(cover.end-cover.first);
          goto refill;
        }
      }
    }
  } else {
    p->chat_version=(RFStoreVersion){0};
    if (chat) {
      /* Fetch writes in place, even when a later row fails. Don't keep
       * old hit targets or expose a partially updated page. */
      p->win_n=p->win_older=0;
      chat_clear(p);
    }
    p->notice=window_error;
  }
}

#include "chat_transitions.h"

static void prepare_rows(App *app)
{
  prepare_window(app);
  chat_motion_prepare(app);
  app->pane->lv.continuous=0;
#ifdef RF_NOC_CLIENT
  if (app->pane->screen == DETAIL && app->pane->module == RF_MESS)
    prefetch_entries(app, rf_list_range(&app->pane->lv, area_height(app), 86, total_rows(app)));
#endif
}

static RFState row_state(void *ctx, int row)
{
  const RowCtx *rc = ctx;
  return rc->outgoing ? RF_STATE_NORMAL : state_for(rc->app, ELEM_ROWS + row);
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

static void floor_task_title(char out[RF_TITLE_SIZE],const char *raw);
#include "chat.h"
#include "cell.h"
#include "roster.h"
#include "floor_collections.h"
#include "mail_view.h"
#ifdef RF_HELM_MEDIA
#ifdef RF_BENCH_ARTWORK
#include "../tests/bench_artwork.h"
#endif
#include "media_view.h"
#endif
#ifdef __EMSCRIPTEN__
#include "../web/document_io.h"
#endif
static void open_document_url(App *app,const char *url)
{
  if (!rf_external_link(url)) return;
#ifdef __EMSCRIPTEN__
  int ok=document_external(url);
#elif defined(__IPHONEOS__)
  int ok=rf_ios_open_external(url);
#else
  int ok=SDL_OpenURL(url)==0;
#endif
  if (!ok) app->pane->notice="Could not open link";
  app->dirty=1;
}
#include "rec_view.h"
#ifdef RF_NOC_CLIENT
#include "bunk_view.h"
#endif

static void draw_row(void *ctx, SDL_Renderer *renderer, const RFTheme *theme,
                     int row, int y, int width, int dx)
{
  int extra = width - WIDTH;
  RowCtx *rc = ctx;
  App *app = rc->app;
  int height = row_h(ctx);
  const RFRowSource rows = rc->view->rows;
  if (rows.kind == RF_ROWS_NONE && rc->view->screen == LIST) {
#ifdef RF_NOC_CLIENT
    if (rc->view->module==RF_BUNK) {
      bunk_draw(app,&app->panes[rc->view->depth],row,dx,y,width,row_state(ctx,row)); return;
    }
    if (rc->view->module==RF_REC) {
      rec_draw(app,&app->panes[rc->view->depth],row,dx,y,width,row_state(ctx,row)); return;
    }
#endif
    const Pane *p=&app->panes[rc->view->depth];
    if (p->workspace==FLOOR_MENU) floor_collection_draw(app,p,row,dx,y,width,row_state(ctx,row));
    else workspace_draw(app,p,row,dx,y,width,row_state(ctx,row));
    return;
  }
  if (rows.kind == RF_ROWS_ENTRIES && (rc->view->module == RF_MESS || app->networked)) {
    chat_draw(rc, row, y, width, dx, theme);
    return;
  }
  if (rows.kind == RF_ROWS_SESSIONS || rows.kind == RF_ROWS_THREADS) {
    int idx=rf_rows_slot(rows,row);
    if (idx<0) return;
    const Pane *list=&app->panes[rc->view->depth];
    const Pane *child=rc->outgoing ? NULL : cell_destination(app,list);
    SDL_Rect box={dx,y,width,height};
    if (rows.kind==RF_ROWS_SESSIONS)
      session_cell(app,box,&rows.units[idx],child,row_state(ctx,row),row);
    else conversation_cell(app,box,&rows.threads[idx],list,child,row_state(ctx,row));
    return;
  }
  if ((long)row < rc->view->count) {
    int idx = rf_rows_slot(rows, rc->view->count - 1 - (long)row);
    if (idx < 0) return;
    const RFEntry *item = &rows.entries[idx];
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, width - 34, height - 10 }, theme->plate);
    rf_fill(renderer, (SDL_Rect){ 17 + dx, y + 5, 2, height - 10 }, theme->edge);
    char body[RF_TEXT_SIZE];
    const char *text = item->doc_state==RF_DOC_STALE ? item->text : item->preview;
    if (item->redacted) text = "[Message redacted]";
    else {
      size_t used;
      if (item->doc_state==RF_DOC_STALE && item->parts[0]) {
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
      text = body;
    }
    rf_label(&app->ui, item->author, 32 + dx, y + 10, 270 + extra, 1, RF_ACCENT);
    rf_label(&app->ui, text, 32 + dx, y + 31, 293 + extra, 2, item->redacted ? RF_BODY_MUTED : RF_BODY);
  } else {
    long q = (long)row - rc->view->count;
    if (q < 0 || (size_t)q >= rows.pending_n) return;
    const RFSend *item = &rows.pending[rows.pending_n - (size_t)q - 1];
    rf_plate(renderer, (SDL_Rect){ 43 + dx, y + 5, width - 60, height - 10 },
             theme, RF_STATE_NORMAL);
    const char *state = "YOU / LOCAL OUTBOX";
    if (app->networked) state = outbox_label(item->status);
    if (app->networked && item->status == RF_UNKNOWN && app->pane->session_detail && !app->pane->session_managed)
      state = "Unknown · verify before resending";
    rf_label(&app->ui, state, 61 + dx, y + 11, 200, 1, app->networked && item->status == RF_FAILED ? RF_ACCENT : RF_SIGNAL);
    /* Retry affordance: FAILED is the one state a tap can act on; the tap
     * re-queues the same durable operation for the worker's status lookup
     * before any re-dispatch (see click()). */
    if (app->networked && item->status == RF_FAILED)
      rf_text_icon(&app->ui,"RETRY",width-83+dx,y+11,66,13,1,theme->brass,RF_ICON_INLINE_NEXT);
    rf_label(&app->ui, item->text, 61 + dx, y + 34, 263 + extra, 2, RF_BODY);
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

#include "keyboard_motion.h"

#ifdef RF_NOC_CLIENT
static void draft_load(App *app);
static void tool_action(App *app, int tool)
{
  Pane *p=app->pane;
  int goal=*p->goal_action.selection!=0;
  const char *target=goal ? p->goal_action.selection : p->thread;
  RFFloorAccess current=rf_floor_access(&app->store,target);
  /* Receipts carry the observed cursor to NOC for per-goal validation.
   * Execution commands still require an unchanged list here. */
  if (goal && tool!=0) {
    char cursor[RF_CURSOR_SIZE];
    if (rf_store_cursor_get(&app->store,RF_FLOOR,cursor)!=SQLITE_OK || strcmp(cursor,p->goal_action.cursor)) {
      p->notice="Session list changed — reopen the actions";
      return;
    }
  }
  if ((tool==1 || tool==2) && (strcmp(current.request,p->request_id) || !(tool==1 ? current.wrap : current.cancel))) {
    p->notice="Request changed — action not sent";
    return;
  }
  char path[512];
  if (!app->networked) return;
  if (tool!=0 && rf_noc_worker_busy(app->noc)) {
    app->pane->notice = "Action in flight";
    return;
  }
  const char *kind = NULL, *json = NULL;
  switch (tool) {
    // @relation(RF-SW-HELM-025, scope=range_start, role=Implementation)
    case 5:
      if (!current.retention || current.keep!=p->access.keep) {
        p->notice="Session changed — action not sent";
        return;
      }
      snprintf(path,sizeof path,"/api/pi-sessions/%s/retention",p->thread);
      kind="retention";
      json=current.keep ? "{\"keepForever\":false}" : "{\"keepForever\":true}";
      break;
    // @relation(RF-SW-HELM-025, scope=range_end)
    case 0:
      if (goal) {
        if (strlen(p->goal_action.read_key)!=64 || !*p->goal_action.cursor) return;
        snprintf(path,sizeof path,"/api/pi-sessions/%s/read?%s=%.52s",p->goal_action.read_key,
          p->goal_action.mark_unread ? "unreadGoal" : "goal",p->goal_action.cursor);
        kind="read";
        break;
      }
      if (floor_controls(app)) {
        const char *cursor=p->list_cursor;
        if (!current.root || !current.goal_unread || strcmp(current.request,p->request_id) ||
            strlen(p->thread)!=64 || !*cursor || strlen(cursor)>52 || cursor[strspn(cursor,"abcdef0123456789-:")]) {
          p->notice="Goal changed — refresh before marking read";
          return;
        }
        snprintf(path,sizeof path,"/api/pi-sessions/%.64s/read?goal=%.52s",p->thread,cursor);
        kind="read";
        break;
      }
      if (!*p->read_token || current.tip || !rf_store_same_version(p->chat_version,rf_store_floor_version(&app->store))) {
        p->notice="Refresh the latest transcript before marking seen";
        return;
      }
      (void)snprintf(path, sizeof path, "/api/pi-sessions/%s/read?at=%s", p->thread,p->read_token);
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
      if (strcmp(app->pane->cancel_target,app->pane->request_id)) return;
      (void)snprintf(path, sizeof path, "/api/requests/%s/cancel", app->pane->request_id);
      kind = "cancel";
      break;
    default: return;
  }
  if (!rf_noc_worker_action(app->noc, kind, path, json))
    app->pane->notice = tool==0 ? "Read queue full — try again" : "Could not queue action";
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
 * appends a diamond placeholder to the draft and records its pack and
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
  Pane *p=app->pane;
  if (!app->networked || !app->noc || !p->picker_view) return;
  for (size_t i=0;i<p->picker_assets_n;i++)
    pack_texture(app,p->thread,p->picker_packs[p->asset_section[i]].id,p->picker_assets[i].id,1);
#else
  (void)app;
#endif
}

static void picker_refresh(App *app)
{
  Pane *p=app->pane;
  if (!p->picker_view) return;
  p->image_mode=rf_store_pack_scope(&app->store,p->thread,p->pack_scope);
  if (app->networked && p->image_mode<0) {
    p->picker_assets_n=0;
    p->picker_packs_n=p->picker_total=0;
    p->notice="Packs unavailable";
    return;
  }
  const char *target=pack_target(p,p->thread);
  int cols=picker_columns(app), units=picker_units(app);
  p->picker_assets_n=0;
  for (;;) {
    p->picker_packs_n=rf_store_sections(&app->store,target,p->picker_view==2 ? "emoji" : "sticker",
      cols,p->pack_first,units+2,p->picker_packs,p->sections,&p->picker_total);
    int limit=SDL_max(0,p->picker_total-units);
    if (p->pack_first<=limit) break;
    p->pack_first=limit;
  }
  for (int i=0;i<p->picker_packs_n;i++) {
    RFSection section=p->sections[i];
    int top=section.start+1;
    int first=SDL_max(0,(p->pack_first-top)/2)*cols;
    int end=SDL_min(section.count,((p->pack_first+units+3-top)/2)*cols);
    if (end<=first) continue;
    size_t n=0, offset=p->picker_assets_n;
    size_t limit=SDL_min((size_t)(end-first),RF_PAGE_MAX-offset);
    if (!limit || rf_store_pack_assets_at(&app->store,target,p->picker_packs[i].id,first,
        p->picker_assets+offset,limit,&n)!=SQLITE_OK) continue;
    for (size_t j=0;j<n;j++) {
      p->asset_section[offset+j]=i;
      p->asset_index[offset+j]=first+(int)j;
    }
    p->picker_assets_n+=n;
  }
  picker_prefetch(app);
}

static void picker_fetch(App *app, const char *kind, const char *room,
                         const char *pack)
{
#ifdef RF_NOC_CLIENT
  if (!app->networked || !app->noc) return;
  /* Defer only a catalog read, never an import or send. */
  int read=!strcmp(kind,"packs");
  /* The account catalog is maintained by the background lane. */
  if (app->pane->pack_scope[0]) {
    app->pane->picker_read_pending=0;
    return;
  }
  if (rf_noc_worker_busy(app->noc)) {
    if (read) app->pane->picker_read_pending=app->pane->picker_view;
    else app->pane->notice="Action in flight";
    return;
  }
  if (read) app->pane->picker_read_pending=0;
  if (!rf_noc_worker_action(app->noc, kind, pack_target(app->pane,room), pack))
    app->pane->notice = "Could not queue action";
#else
  (void)app; (void)kind; (void)room; (void)pack;
#endif
}

static void picker_open(App *app)
{
  app->pane->presentation.touch=(RFTouch){.kind=PRESENT_PACKS};
  app->pane->notice=NULL;
  app->pane->pack_first=app->pane->tab_first[0];
  app->pane->expanded=1;
  app->pane->picker_view = 1;
  app->pane->presentation.touch.shift=app->pane->tab_shift[0];
  picker_refresh(app);                         /* committed rows first */
  /* Background sync refreshes committed catalogs. Do not contend with a
   * legacy import for the foreground action slot on a warm open. */
  if (app->pane->image_mode>=0 && !app->pane->picker_total) picker_fetch(app, "packs", app->pane->thread, NULL);
  app->dirty = 1;
}

static void picker_close(App *app)
{
  Pane *p=app->pane;
  if (p->picker_view) {
    p->tab_first[p->picker_view-1]=p->pack_first;
    p->tab_shift[p->picker_view-1]=p->presentation.touch.shift;
  }
  p->picker_view=p->picker_read_pending=0;
  app->dirty = 1;
}

static void picker_tab(App *app,int tab)
{
  Pane *p=app->pane;
  if (p->picker_view==tab) return;
  int pending=p->picker_read_pending;
  picker_close(app);
  p->picker_view=tab;
  p->picker_read_pending=pending;
  p->pack_first=p->tab_first[tab-1];
  p->presentation.touch=(RFTouch){.kind=PRESENT_PACKS,.shift=p->tab_shift[tab-1]};
  p->notice=NULL;
  picker_refresh(app);
}

/* Attach the highlighted asset, then close the overlay so the composer shows
 * the result. A sticker replaces the composition and is sent alone; an inline
 * emoji is appended as a placeholder. */

static void picker_attach(App *app, size_t index)
{
  if (!app->pane->picker_view || index >= app->pane->picker_assets_n) return;
  const RFPackAsset *asset = &app->pane->picker_assets[index];
  const RFPack *pack=&app->pane->picker_packs[app->pane->asset_section[index]];
  if (app->pane->image_mode<0 || !pack->imported) return;
  if (app->pane->image_mode==1 || !strcmp(pack->kind, "sticker")) {
    RFArtworkOut out;
    rf_artwork_init(&out, app->pane->artwork, sizeof app->pane->artwork);
    if (rf_artwork_add_sticker(&out, pack->id, asset->id) != 0) {
      app->pane->notice = "Sticker selection failed";
      return;
    }
    stop_text(app);
    app->pane->notice = "Sticker attached; draft kept";
  } else {
    if (app->pane->emoji_n >= RF_ARTWORK_MAX) {
      app->pane->notice = "At most 16 custom emoji";
      return;
    }
    app->pane->artwork[0] = '\0';      /* switch from sticker to inline emoji */
    size_t used = strlen(app->pane->draft);
    if (used + sizeof RF_DIAMOND - 1 > TEXT_LIMIT) {
      app->pane->notice = "Draft full";
      return;
    }
    memcpy(app->pane->draft + used, RF_DIAMOND, sizeof RF_DIAMOND);
    app->pane->emoji_tokens[app->pane->emoji_n].marker=used+1;
    (void)snprintf(app->pane->emoji_tokens[app->pane->emoji_n].pack,
                   sizeof app->pane->emoji_tokens[app->pane->emoji_n].pack, "%s",
                   pack->id);
    (void)snprintf(app->pane->emoji_tokens[app->pane->emoji_n].asset,
                   sizeof app->pane->emoji_tokens[app->pane->emoji_n].asset, "%s",
                   asset->id);
    app->pane->emoji_n++;
    app->pane->notice = "Emoji attached";
  }
  draft_flush(app);
  picker_close(app);
}

#ifdef RF_NOC_CLIENT
/* Resolve the draft into the exact text and flat artwork to queue. A selected
 * sticker is sent alone with empty text; otherwise the bound diamond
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
    choices[i].marker = app->pane->emoji_tokens[i].marker;
    choices[i].pack = app->pane->emoji_tokens[i].pack;
    choices[i].asset = app->pane->emoji_tokens[i].asset;
  }
  RFArtworkOut out;
  rf_artwork_init(&out, artwork, artwork_cap);
  rf_compose_resolve(app->pane->draft, choices, app->pane->emoji_n, text, text_cap, &out);
}
#endif

static int composer_allowed(const App *app, const Pane *p)
{
  if (floor_list(p)) return app->networked && !p->search_on;
  return p->screen == DETAIL && has_chat_bar(app,p);
}

#include "photo_draft.h"

static int compose_ready(const App *app)
{
  const Pane *p=app->pane;
  if (p->picking) return 0;
  if (p->photo_draft.key) return mess_actions(app) && p->photo_draft.allowed && !p->view_root[0] && !p->composing;
  if (app->networked && p->module==RF_MESS && !p->can_queue) return 0;
  /* Ready when there is sendable content: non-whitespace draft text, a
   * selected sticker (sent alone with an empty draft), or inline-emoji
   * placeholders. The IME composition must be settled. */
  return composer_allowed(app, app->pane) && !app->pane->view_root[0] &&
    (!sessions_mode(app) || (app->pane->goal_open && !app->pane->list_menu && app->pane->roots.count)) &&
    (!app->pane->steer || app->pane->access.steer) &&
    !app->pane->composing &&
    (app->pane->artwork[0] || app->pane->emoji_n ||
     app->pane->draft[strspn(app->pane->draft, " \t\r\n")] != '\0');
}

#include "sync_ui.h"
#include "floor_timeline.h"
#include "controls.h"

static int hit(App *app, int x, int y)
{
  RFControls pass = { .x = x, .y = y };
  Pane *p = app->pane;
  if (query_controls(app, &pass) || pass.result || p->screen == HOME)
    return pass.result;
  if (y >= list_top(app) && y < list_top(app) + list_height(app) &&
      (p->screen == DETAIL || (x >= 0 && x < app->width))) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    RFListView shown;
    const RFListView *visible=list_presented(app,&shown);
    int i = rf_list_row_at(visible, &model, list_top(app), y, list_height(app));
    if (p->workspace==MAIL_READ)
      return mail_part_at(&p->mail.document,i)>=0 ? ELEM_ROWS+i : ELEM_NONE;
    if (p->module==RF_BUNK && bunk_agenda(&p->bunk) && p->lv.measured && i==p->lv.first)
      return ELEM_NONE;
    if (p->module==RF_BUNK && bunk_detail(&p->bunk) &&
        (p->bunk.kind!=LINK_CONTACT || x<app->width-78 || i<0 || i>=p->bunk.length ||
         !p->bunk.lines[i].label)) return ELEM_NONE;
    if (i>=0 && row_source(app).kind==RF_ROWS_ENTRIES) {
      long slot=p->count-1-i-p->win_first, index=i-p->lv.first;
      if (slot>=0 && slot<p->win_n && index>=0 && index<p->lv.measured && p->lv.flags[index]) {
        int end=list_top(app)+rf_list_y(visible,i,CHAT_ESTIMATE)-(int)visible->pos+
          p->lv.offset[index+1]-p->lv.offset[index];
        if (y>=end-p->lv.flags[index]) return y<end && p->flags[slot].grouped && p->flags[slot].count ?
          ELEM_FLAGS+(int)slot : ELEM_NONE;
      }
      if ((p->module==RF_MESS || i>=p->count) && !chat_bubble_hit(app,visible,i,x,y)) return ELEM_NONE;
      /* A transient gap beside an agent card is not part of its hit target. */
      if (p->motion.gap || p->motion.closing) {
        int top=list_top(app)+rf_list_y(visible,i,CHAT_ESTIMATE)-(int)visible->pos;
        int h=rf_list_y(&p->lv,i+1,CHAT_ESTIMATE)-rf_list_y(&p->lv,i,CHAT_ESTIMATE);
        if (y<top || y>=top+h) return ELEM_NONE;
      }
    }
    if (i>=0 && sessions_mode(app) && (size_t)i<p->smodel.count && goal_actionable(&p->smodel.units[i])) {
      int h=row_height(app),top=list_top(app)+i*h-(int)visible->pos;
      SDL_Rect status=cell_status_box((SDL_Rect){0,top,app->width,h});
      if (SDL_PointInRect((&(SDL_Point){x,y}),&status)) return ELEM_STATUS_BASE+i;
    }
    if (i >= 0) return ELEM_ROWS + i;
  }
  return ELEM_NONE;
}

static int box_for(App *app, int id, SDL_Rect *out)
{
  RFControls pass = { .find_id = id };
  int modal = query_controls(app, &pass);
  if (pass.result) { *out = pass.frame; return 1; }
  if (modal) return 0;
  if (id >= ELEM_ROWS && app->pane->screen == LIST && app->pane->count > 0) {
    int status=id>=ELEM_STATUS_BASE;
    int i = id - (status ? ELEM_STATUS_BASE : ELEM_ROWS);
    if (i >= 0 && (long)i < app->pane->count) {
      if (bunk_agenda(&app->pane->bunk)) {
        const RFListView *lv=&app->pane->lv;
        if (lv->measured && i==lv->first) return 0;
        int y=list_top(app)+rf_list_y(lv,i,row_height(app))-(int)lv->pos;
        *out=(SDL_Rect){16,y+4,app->width-32,row_height(app)-9};
        return 1;
      }
      int s = rf_scroll_clamp((int)list_display_pos(app), list_height(app),
                              row_height(app), total_rows(app));
      if (status) {
        int h=row_height(app);
        *out=cell_status_box((SDL_Rect){0,list_top(app)+i*h-s,app->width,h});
        return 1;
      }
      *out = (SDL_Rect){ 16, list_top(app) + i * row_height(app) - s + 4,
                         app->width - 32, row_height(app) - 9 };
      return 1;
    }
  }
  return 0;
}

#ifdef RF_SYSTEM_TEST
#include "../tests/system/observe.h"
#endif
#include "views.h"

static void draw_panes(App *app)
{
  if (app->multi) {
    SDL_Rect surface = { 0, app->viewport_top, app->viewport_w, app->height };
    for (int i = HOME; i <= (int)app->leaf; ++i) {
      SDL_Rect bounds = { pane_x(app, i), app->viewport_top, app->width, app->height };
      if (bounds.x >= app->viewport_w || bounds.x + bounds.w <= 0) continue;
      app->pane = &app->panes[i];
      (void)SDL_RenderSetViewport(app->renderer, &bounds);
      draw_pane(app);
    }
    (void)SDL_RenderSetViewport(app->renderer, &surface);
    for (int i = LIST; i <= (int)app->leaf; ++i) {
      int x = pane_x(app,i);
      if (x > 0 && x-PANE_DIVIDER < app->viewport_w)
        rf_fill(app->renderer,(SDL_Rect){x-PANE_DIVIDER,0,PANE_DIVIDER,app->height},app->theme->edge);
    }
    int content = strip_width(app);
    if (content > app->viewport_w) {
      int thumb_x = (int)((double)app->offset * app->viewport_w / content);
      int thumb_w = (int)((double)app->viewport_w * app->viewport_w / content);
      rf_fill(app->renderer, (SDL_Rect){ 0, app->height - 4, app->viewport_w, 4 }, app->theme->plate);
      rf_fill(app->renderer, (SDL_Rect){ thumb_x, app->height - 4, thumb_w, 4 }, app->theme->edge);
    }
    app->pane = &app->panes[app->leaf];
  } else if (app->slide && app->dir > 0 && app->panel_gap) {
    /* Move the entire compact pane, including fixed headers, footers and
     * overlays. The outgoing snapshot disappears at first contact. */
    SDL_Rect surface;
    SDL_RenderGetViewport(app->renderer,&surface);
    SDL_Rect bounds={app->panel_gap-app->width,app->viewport_top,app->width,app->height};
    if (app->ghost.view.lv) {
#ifdef RF_SYSTEM_TEST
      /* Cold fragment navigation can paint the outgoing pane before any
       * live pane has reached the presentation probe. */
      const View *out=&app->ghost.view;
      rf_observe_pane(out->depth,bounds.x,bounds.w,out->top,out->height,out->lv->pos,out->lv->bar);
#endif
      (void)SDL_RenderSetViewport(app->renderer,&bounds);
      draw_screen(app,&app->ghost.view,0,-1,0);
    }
    bounds.x=app->panel_gap;
    (void)SDL_RenderSetViewport(app->renderer,&bounds);
    draw_pane(app);
    (void)SDL_RenderSetViewport(app->renderer,&surface);
  } else {
    draw_pane(app);
  }
}

static void draw(App *app)
{
#ifdef RF_NOC_CLIENT
  if (app->leaf>=WORKSPACE_DEPTH && app->panes[LIST].module==RF_BUNK &&
      app->panes[app->leaf].bunk.meta.ready && bunk_denied(app)) bunk_erase(app);
#endif
  ++app->frame;
#ifdef RF_SYSTEM_TEST
  rf_observe_begin(app->frame, app->viewport_w, app->viewport_h, app->leaf, !!app->panes[app->leaf].photo[0]);
#endif
  rf_ui_begin(&app->ui, app->renderer, app->theme, app->frame, 8);
  /* Clear the entire backbuffer, including pixels outside the viewport. */
  SDL_Color bg = app->theme->soot;
  (void)SDL_SetRenderDrawColor(app->renderer, bg.r, bg.g, bg.b, bg.a);
  (void)SDL_RenderClear(app->renderer);
#ifdef RF_HELM_MEDIA
  app->video_spinner=0;
#endif
  int covered=app_layer(app)==PRESENT_PLAYER && !app->overlay.offset;
  if (!covered) draw_panes(app);
  if (app_layer(app)) {
#ifdef RF_SYSTEM_TEST
    rf_observe_overlay();
#endif
    SDL_Rect previous=layer_begin(app,&app->overlay,!covered);
#ifdef RF_HELM_MEDIA
    if (app->player.open) {
      RFControls pass={.paint=&app->ui,.pressed=app->player.pressed};
      app->ui.theme=&rf_after_hours;
      player_controls(app,&pass);
      app->ui.theme=app->theme;
    } else
#endif
    {
      RFControls dialog={.paint=&app->ui,.pressed=app->sync_pressed};
      sync_dialog(app,&dialog);
    }
    SDL_RenderSetViewport(app->renderer,&previous);
  }
#ifdef RF_BENCHMARK
  app->bench.misses += app->ui.misses;
#endif
  app->dirty = app->ui.next_frame;
}

/* The durable queue is the only boundary that can consume a draft. */
static int queue_draft(App *app)
{
  /* A failed last edit must not leave an older draft behind after dispatch. */
  if (!draft_flush(app)) return 0;
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    if (app->pane->module == RF_FLOOR && app->pane->session_detail) {
      RFNocCompose action = app->pane->steer ? RF_NOC_STEER :
        app->pane->session_managed ? RF_NOC_REPLY : RF_NOC_PROMPT;
      return rf_noc_queue_floor_action(&app->store, action, app->pane->thread,
                                       app->pane->request_id, app->pane->agent_id, app->pane->draft);
    }
    if (floor_list(app->pane)) {
      const RFRoots *roots=&app->pane->roots;
      return roots->count && rf_noc_queue_goal(&app->store,app->pane->draft,roots);
    }
    char text[RF_TEXT_SIZE], artwork[RF_ART_SIZE];
    rf_compose_send(app, text, sizeof text, artwork, sizeof artwork);
    return rf_noc_queue_draft(&app->store, app->pane->module, app->pane->thread,
                              text, artwork, app->pane->draft);
  }
#endif
  RFSend send = { .module = app->pane->module, .created = (int64_t)time(NULL) };
  unsigned int nonce[4];
  sqlite3_randomness((int)sizeof nonce, nonce);
  (void)snprintf(send.operation, sizeof send.operation,
                 "preview-%08x%08x%08x%08x", nonce[0], nonce[1], nonce[2], nonce[3]);
  (void)snprintf(send.thread, sizeof send.thread, "%s", app->pane->thread);
  if (app->pane->goal_open) return rf_store_send_goal(&app->store,&send,app->pane->draft)==SQLITE_OK;
  (void)snprintf(send.text, sizeof send.text, "%s", app->pane->draft);
  return rf_store_send(&app->store, &send) == SQLITE_OK;
}

static void sessions_rebuild(App *app)
{
  Pane *p = app->pane;
#ifdef RF_NOC_CLIENT
  /* A modal opened before initial sync can acquire its first catalog. */
  if (p->goal_open && !p->roots.count) (void)rf_store_roots(&app->store,&p->roots);
#endif
  p->q.search = p->search;
  RFStoreVersion version=rf_store_floor_version(&app->store);
  /* Reuse only exact query matches on the same committed FLOOR generation. */
  int same=rf_store_same_version(p->session_version,version) &&
    p->built_query.scope==p->q.scope && p->built_query.sort==p->q.sort &&
    p->built_query.unread==p->q.unread && !strcmp(p->built_search,p->search);
  /* Capture before the catalog scan: a concurrent feed commit may make the
   * list stale, but can never give an older row a newer read authority. */
  if (!same && rf_store_cursor_get(&app->store,RF_FLOOR,p->list_cursor)!=SQLITE_OK) p->list_cursor[0]=0;
  /* An unrelated receipt can arrive between pointer down and up. Preserve
   * the tap only if this slot still names the same receipt and direction. */
  size_t pressed=p->pressed>=ELEM_STATUS_BASE ? (size_t)(p->pressed-ELEM_STATUS_BASE) : SIZE_MAX;
  char receipt[65]="";
  int unread=0;
  if (!same && pressed<p->smodel.count) {
    strcpy(receipt,p->smodel.units[pressed].read_key);
    unread=p->smodel.units[pressed].unread;
  }
  int rc=same ? SQLITE_OK : rf_session_refresh(&app->store,&p->q,&p->smodel);
  if (!same && pressed!=SIZE_MAX && (rc!=SQLITE_OK || !*receipt || pressed>=p->smodel.count ||
      strcmp(receipt,p->smodel.units[pressed].read_key) || unread!=p->smodel.units[pressed].unread))
    p->pressed=ELEM_NONE;
  if (!same && rc==SQLITE_OK) for (size_t i=0;i<p->smodel.count;++i) {
    RFUnit *u=&p->smodel.units[i];
    /* Only check cancellation here when it would be the sole action. */
    if (u->can_cancel && u->has_session && !*u->read_key)
      u->can_cancel=rf_floor_access(&app->store,u->session_key).cancel;
  }
  if (*p->goal_action.selection) {
    RFFloorAccess live=rf_floor_access(&app->store,p->goal_action.selection);
    p->can_wrap=live.wrap && !strcmp(live.request,p->request_id);
    p->can_cancel=live.cancel && !strcmp(live.request,p->request_id);
  }
  p->session_version=rc==SQLITE_OK ? version : (RFStoreVersion){0};
  p->built_query=p->q;
  p->built_query.search=p->built_search;
  strcpy(p->built_search,p->search);
  p->count = rc == SQLITE_OK ? (long)p->smodel.count : 0;
  /* A receipt outcome can arrive in the same frame as its sync update. */
  if (rc!=SQLITE_OK) p->notice="Could not load sessions";
  else if (p->notice!=app->outcome_buf) p->notice=NULL;
  app->pane->win_first = -1;
  app->pane->win_n = 0;
}

static void refresh_list(App *app)
{
  if (app->pane->workspace==FLOOR_MENU) {
    sessions_rebuild(app);
    app->pane->count=SDL_arraysize(floor_collections);
    app->dirty=1;
    return;
  }
  if (app->pane->module==RF_BUNK) { app->pane->count=2; return; }
  if (app->pane->workspace != CHAT_LIST) {
    if (app->pane->workspace == MESS_MENU) mess_menu_open(app,app->pane);
    return;
  }
  long count = 0;
  if (sessions_mode(app)) {
    sessions_rebuild(app);
  } else {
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
#ifdef RF_NOC_CLIENT
  app->pane->generation=++app->next_generation;
#endif
  app->dirty = 1;
}

static void select_screen(App *app)
{
  const Pane *pane = app->pane;
#ifdef RF_NOC_CLIENT
  RFModule module = pane->screen == HOME ? app->panes[LIST].module : pane->module;
  rf_noc_worker_select(app->noc, module, pane->screen == DETAIL ||
    pane->workspace==REC_READER ? pane->thread : "");
#endif
  SDL_SetWindowTitle(app->window, pane->screen == DETAIL ? pane->title :
                     pane->screen == LIST ? (pane->module == RF_MESS ? workspace_title(pane) : module_name(pane->module)) : "refAInery");
}

static void refresh_pending(App *app)
{
  Pane *p = app->pane;
  p->motion.changed=1;
  p->pending_n = 0;
  if (p->view_root[0] || p->access.tip) return; /* No live outbox inside a pinned branch. */
  size_t n = 0;
  if (rf_store_outbox(&app->store, p->module, p->thread, p->win_pending, OUTBOX_MAX, &n) != SQLITE_OK) return;
#ifdef RF_NOC_CLIENT
  if (p->module == RF_MESS)
    for (size_t i = 0; i < n; ++i) rf_noc_project_art(&p->win_pending[i]);
#endif
  p->pending_n = n;
}

/* Literal readers for a FLOOR quote or pending send have no entry ID.
 * Re-certify only the same snapshot, never a reused slot or edited body. */
static void refresh_floor_literal(Pane *p,RFStoreVersion version)
{
  RFReader *r=&p->reader;
  if (!r->text || !r->version.kind || r->selection[0]) return;
  int same=0;
  if (r->pending_operation[0]) {
    for (size_t i=0;i<p->pending_n;i++) {
      const RFSend *send=&p->win_pending[i];
      if (!strcmp(send->operation,r->pending_operation) && !strcmp(send->text,r->text)) same=1;
    }
  } else same=p->reply_open && !strcmp(p->reply_body,r->text);
  if (same && version.kind) r->version=version;
  else reader_close(r);
}

static void refresh_detail_at(App *app,RFStoreVersion version)
{
  Pane *p = app->pane;
#ifdef RF_NOC_CLIENT
  /* A tier commit can be visible before its worker outcome. Use its
   * committed value for both group membership and document authority. */
  if (tools_visible(app)) p->tier=rf_noc_tier(&app->store,p->thread);
#endif
  if (p->session_detail) {
    p->access=rf_floor_access(&app->store,p->thread);
    if (app->networked) strcpy(p->title,p->access.title);
    if (p->access.removed && !p->request_only && app->networked) {
      reader_close(&p->reader);
      p->panel.section=p->stats_open=p->agents_open=p->more_open=p->reply_open=0;
      p->title[0]=p->participant[0]=0;
      p->notice="Session no longer available";
    }
    if (p->access.root && p->session_managed && rf_store_cursor_get(&app->store,RF_FLOOR,p->list_cursor)!=SQLITE_OK)
      p->list_cursor[0]=0;
    p->can_cancel=p->access.cancel;
    p->can_wrap=p->access.wrap;
    if (!p->can_cancel) p->cancel_armed=0;
    snprintf(p->request_id,sizeof p->request_id,"%s",p->access.request);
    snprintf(p->agent_id,sizeof p->agent_id,"%s",p->access.agent);
    if (p->request_only) p->notice=p->can_cancel ? "Waiting for session" : "Request no longer active";
  }
#ifdef RF_NOC_CLIENT
  /* A live permission change must not turn a pending send or a steering
   * instruction into a reply. Switch draft keys only after saving the old one. */
  int steer=app->networked && p->session_detail && !p->request_only && p->access.steer;
  if (p->session_detail && p->steer!=steer) {
    if (p->pressed==ELEM_QUEUE || p->pressed==ELEM_COMPOSER) p->pressed=ELEM_NONE;
    if (!p->search_on && app->text_pane==p) stop_text(app);
    if (app->resume_editor==p) app->resume_editor=NULL;
    if (draft_flush(app)) {
      p->steer=steer;
      draft_load(app);
    }
  }
  if (p->session_detail) {
    int allowed=steer || (p->session_managed ? p->access.reply : p->access.prompt);
    p->can_queue=app->networked && p->steer==steer && allowed;
  } else p->can_queue=app->networked && rf_noc_can_queue(&app->store,p->module,p->thread);
  if (p->session_detail && !p->can_queue && !p->search_on && app->text_pane==p) stop_text(app);
#endif
  long count = 0;
  if (p->module == RF_MESS) {
    if (app->networked) {
      RFThread room={0};
      char name[RF_TITLE_SIZE];
      if (rf_store_room(&app->store,p->thread,&room)) strcpy(p->title,conversation_name(&room,name));
      else p->title[0]=0;
      photo_draft_refresh(app);
    }
    if (!p->can_queue && app->networked && app->text_pane==p) stop_text(app);
    p->image_mode=rf_store_pack_scope(&app->store,p->thread,p->pack_scope);
    char target[RF_ID_SIZE] = "";
    if (mess_actions(app) && rf_store_mess_target(&app->store,p->thread,target) != SQLITE_OK)
      target[0] = 0;
    /* A refresh between press and release must not retarget a public receipt. */
    if (p->pressed == ELEM_MESS_READ && strcmp(p->read_target,target)) p->pressed = ELEM_NONE;
    snprintf(p->read_target,sizeof p->read_target,"%s",target);
  }
  if (group_view(p) && !p->tier) p->tier=2;
  /* Thread browsing counts the committed replies under view_root; the
   * conversation keeps the entries count. Both are immediate reads. */
  int ok = app->pane->view_root[0] ?
    rf_store_thread_reply_count(&app->store, app->pane->module, app->pane->thread,
                                app->pane->view_root, &count) :
    group_view(p) ? rf_group_index(&app->store,p->thread,p->tier,!p->lead_only && !p->access.tip,p->newest,&p->timeline) :
    rf_store_entry_count(&app->store, app->pane->module, app->pane->thread, &count);
  if (ok == SQLITE_OK)
    app->pane->count = group_view(p) ? p->timeline.count : count;
  else {
    app->pane->count = 0;
    app->pane->notice = "Local database error";
  }
  refresh_pending(app);
  p->chat_version=ok==SQLITE_OK ? version : (RFStoreVersion){0};
  app->pane->chat_width = 0;
  app->pane->win_first = 0;
  app->pane->win_n = app->pane->win_older = 0;
  app->dirty = 1;
}

static void refresh_detail(App *app)
{
  app->pane->motion=(ChatMotion){0};
  refresh_detail_at(app,floor_chat(app->pane) ? rf_store_floor_version(&app->store) : (RFStoreVersion){0});
}

static void save_anchor(Pane *p, char *id)
{
  long index = p->count - 1 - rf_list_index(&p->lv, (int)p->lv.pos, 86) - p->win_first;
  id[0] = 0;
  if (index >= 0 && index < p->win_n)
    snprintf(id, RF_ID_SIZE, "%s", p->win_entries[index].id);
}

static int restore_anchor(App *app, const char *id, double pos)
{
  Pane *p = app->pane;
  long row = *id ? reading_position(app,id) : -1;
  long old = rf_list_index(&p->lv, (int)pos, 86);
  double inset = pos - rf_list_y(&p->lv, old, 86);
  if (row >= 0) {
    p->lv.first += row - old;
    if (p->lv.first < 0) p->lv.first = p->lv.measured = 0;
  }
  p->lv.pos = row < 0 ? pos : rf_list_y(&p->lv, row, 86) + inset;
  return row >= 0;
}

static void show_quote(App *app,const char *id);

// @relation(RF-SW-HELM-036, scope=range_start, role=Implementation)
static void land_delegation(App *app)
{
  Pane *p=app->pane;
  if (!p->delegation_landing || !group_view(p)) return;
  int report=p->delegation_landing==2;
  long row=rf_group_endpoint(&app->store,&p->timeline,p->thread,report);
  if (row<0) {
    if (p->timeline.pending || !p->count) {
      p->notice=report ? "Waiting for report" : "Waiting for assignment";
      return;
    }
    p->notice=report ? "Report unavailable" : "Assignment unavailable";
    row=report==p->newest ? 0 : p->count-1;
  } else p->notice=NULL;
  p->delegation_landing=0;
  RowCtx ctx={.app=app};
  RFListModel model=make_model(&ctx);
  p->motion.follow=0;
  rf_list_scroll_to(&p->lv,&model,area_height(app),rf_list_y(&p->lv,row,CHAT_ESTIMATE));
}
// @relation(RF-SW-HELM-036, scope=range_end)

static void refresh_visible_detail(App *app)
{
  Pane *p = app->pane;
  if (p->floor_destination==LINK_STATS) return;
  RFStoreVersion version=floor_chat(p) ? rf_store_floor_version(&app->store) : (RFStoreVersion){0};
  int tier=p->tier,tip=p->access.tip;
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  int pinned = !p->down && !p->reader.text && !p->lv.fling &&
    (p->newest ? p->lv.pos <= 2 : p->lv.pos >= rf_list_max(&p->lv, &model, area_height(app)) - 2);
  char anchor[RF_ID_SIZE];
  save_anchor(p, anchor);
  if (p->reply_open) {
    char id[RF_ID_SIZE];
    strcpy(id,p->reply_root);
    p->reply_open=0;
    show_quote(app,id);
    if (!p->reply_open || (p->reader.text && strcmp(p->reader.text,p->reply_body)))
      reader_close(&p->reader);
  }
  long index = p->count - 1 - rf_list_index(&p->lv, (int)p->lv.pos, 86) - p->win_first;
  char neighbor[RF_ID_SIZE] = "";
  if (index >= 0 && index < p->win_n && p->win_n > 1)
    snprintf(neighbor, sizeof neighbor, "%s", p->win_entries[index ? index - 1 : 1].id);
  long old_count=p->count;
  char part[48]="",owner[RF_ID_SIZE]="";
  int64_t line=0,stamp=0;
  if (group_view(p) && index>=0 && index<p->win_n) {
    const RFEntry *e=p->win_entries+index;
    snprintf(part,sizeof part,"%s",e->part);
    snprintf(owner,sizeof owner,"%s",*e->origin ? e->origin : p->thread);
    stamp=e->occurred_ms; line=e->key.time;
  }
  refresh_detail_at(app,version);
  /* Never turn a press on an old slot into actions for another operation. */
  if (p->down && p->pressed>=ELEM_ROWS && p->pressed-ELEM_ROWS>=SDL_min(old_count,p->count))
    p->pressed=ELEM_NONE;
  if (tier!=p->tier || tip!=p->access.tip) p->motion=(ChatMotion){.changed=1};
  p->motion.follow=pinned;
  document_revalidate(app);
  if (floor_chat(p)) refresh_floor_literal(p,p->chat_version);
  if (tier!=p->tier || tip!=p->access.tip) rf_list_reset(&p->lv);
  if (p->activity_line && (tip!=p->access.tip || (p->tier!=1 && p->tier!=2))) p->activity_line=0;
  if (p->activity_line && p->tier==2) {
    /* Goal often fits on one screen, so it qualifies as pinned to the end.
     * An explicit jump overrides that pin even before the oldest page arrives. */
    long at=rf_group_part(&app->store,&p->timeline,p->thread,p->activity_line,"spawn:0");
    p->motion.follow=0;
    double target=at>=0 ? rf_list_y(&p->lv,at,CHAT_ESTIMATE) : (p->newest ? INT_MAX : 0);
    rf_list_scroll_to(&p->lv,&model,area_height(app),target);
    if (at>=0 || !p->timeline.pending) {
      p->activity_line=0;
      if (at<0) p->notice="Delegation unavailable";
    }
  } else if (!pinned && group_view(p) && tier!=p->tier && tip==p->access.tip && stamp>0) {
    long at=rf_group_part(&app->store,&p->timeline,owner,line,part);
    if (at<0) at=rf_group_seek(&p->timeline,stamp);
    if (at>=0) rf_list_scroll_to(&p->lv,&model,area_height(app),rf_list_y(&p->lv,at,CHAT_ESTIMATE));
  } else if (pinned || tier!=p->tier || tip!=p->access.tip) rf_list_scroll_to(&p->lv, &model, area_height(app), p->newest ? 0 : INT_MAX);
  else if (*anchor) {
    double prior = p->lv.pos;
    if (!restore_anchor(app, anchor, prior) && *neighbor) restore_anchor(app, neighbor, prior);
    p->lv.drag_anchor += p->lv.pos - prior;
  }
  land_delegation(app);
}

/* Per-chat drafts: the composer buffer is the only in-memory draft state;
 * the store keeps it per (module,thread) so drafts survive navigation and
 * restarts. go() clears the buffer on every transition, so the load happens
 * here, right after the destination conversation has been selected. */
static const char *draft_key(const Pane *p,char key[80])
{
  if (!p->steer) return p->thread;
  snprintf(key,80,"steer:%.64s",p->thread);
  return key;
}
#ifdef RF_PLATFORM_EDITOR
/* Native editors report a settled string after IME composition. Preserve
 * markers in the unchanged prefix/suffix; never bind pasted diamonds. */
static inline void draft_rebind(Pane *p,const char *text,size_t length)
{
  if (!p->emoji_n) return;
  size_t old=strlen(p->draft), left=0, right=0, kept=0;
  while (left<old && left<length && p->draft[left]==text[left]) left++;
  while (right<old-left && right<length-left && p->draft[old-right-1]==text[length-right-1]) right++;
  for (size_t i=0;i<p->emoji_n;i++) {
    size_t marker=p->emoji_tokens[i].marker;
    if (marker && marker-1+sizeof RF_DIAMOND-1>left) {
      if (marker-1<old-right) continue;
      marker=marker+length-old;
    }
    p->emoji_tokens[kept]=p->emoji_tokens[i];
    p->emoji_tokens[kept++].marker=marker;
  }
  p->emoji_n=kept;
}
#endif

static void draft_load(App *app)
{
  Pane *p = app->pane;
  char bindings[sizeof p->emoji_tokens + 16*RF_ARTWORK_MAX + 1];
  p->emoji_n = 0;
  char key[80];
  int rc = rf_store_compose_get(&app->store, p->module, draft_key(p,key), p->draft, floor_list(p) ? sizeof p->draft : RF_TEXT_SIZE,
                                p->artwork, sizeof p->artwork, bindings, sizeof bindings);
  if (rc != SQLITE_OK) { p->notice = "Cannot load draft"; return; }
  /* Pack and asset ids are ASCII identifiers, never whitespace. */
  for (char *s = bindings; *s && p->emoji_n < RF_ARTWORK_MAX;) {
    size_t marker=0;
    if (*s=='@') {
      char *next=NULL;
      marker=strtoul(s+1,&next,10);
      if (*next!=' ' || marker>strlen(p->draft) ||
          (marker && strncmp(p->draft+marker-1,RF_DIAMOND,sizeof RF_DIAMOND-1))) break;
      s=next+1;
    }
    p->emoji_tokens[p->emoji_n].marker=marker;
    char *mid = strchr(s, ' '), *end = strchr(s, '\n');
    if (!mid || !end || mid >= end || mid - s >= RF_PACK_ID_SIZE || end - mid > RF_ASSET_ID_SIZE) break;
    *mid = *end = 0;
    strcpy(p->emoji_tokens[p->emoji_n].pack, s);
    strcpy(p->emoji_tokens[p->emoji_n++].asset, mid + 1);
    s = end + 1;
  }
}

/* Persist the current draft whenever the composer closes or the conversation
 * changes: navigation back, backgrounding and quit all funnel through here.
 * An empty buffer clears the row so a stale draft never reappears. */
static int mail_save(App *app,Pane *p);
static int draft_flush(App *app)
{
  Pane *p = app->pane;
  p->composer.measured_width=-1;
  if (p->workspace==MAIL_READ) return mail_save(app,p);
  if (p->floor_destination==LINK_STATS) return 1;
  if (p->screen != DETAIL && !(floor_list(p) && app->networked)) return 1;
  if (!p->draft[0]) p->emoji_n = 0;
  char bindings[sizeof p->emoji_tokens + 16*RF_ARTWORK_MAX + 1] = "";
  size_t used = 0;
  for (size_t i = 0; i < p->emoji_n; ++i)
    used += (size_t)snprintf(bindings + used, sizeof bindings - used, "@%zu %s %s\n",
                             p->emoji_tokens[i].marker,p->emoji_tokens[i].pack, p->emoji_tokens[i].asset);
  char key[80];
  int rc = p->draft[0] || p->artwork[0] ?
    rf_store_compose_set(&app->store, p->module, draft_key(p,key), p->draft, p->artwork, bindings) :
    rf_store_draft_clear(&app->store, p->module, draft_key(p,key));
  static const char failed[] = "Draft not saved · check storage";
  if (rc != SQLITE_OK) p->notice = failed;
  else if (p->notice == failed) p->notice = NULL;
  return rc == SQLITE_OK;
}

static void capture_reading(Pane *p, RFReading *reading)
{
  save_anchor(p, reading->id);
  int y = (int)p->lv.pos;
  reading->inset = y - rf_list_y(&p->lv, rf_list_index(&p->lv, y, 86), 86);
}

/* Measure the destination window before applying the saved inset. The
 * estimated row heights can incorrectly pin a short chat to the bottom. */
static int restore_reading(App *app, const RFReading *reading)
{
  Pane *p = app->pane;
  long row = reading->id[0] ? reading_position(app, reading->id) : -1;
  if (row < 0) return 0;
  p->lv.continuous = 0;
  p->lv.pos = rf_list_y(&p->lv, row, 86);
  prepare_rows(app);
  int top = rf_list_y(&p->lv, row, 86);
  int h = rf_list_y(&p->lv, row + 1, 86) - top;
  RowCtx rc = {.app = app};
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&p->lv, &model, area_height(app), top + fmin(h - 1, reading->inset));
  return 1;
}

static void remember_reading(App *app)
{
  Pane *p = app->pane;
  if (p->screen != DETAIL || !p->thread[0] || p->view_root[0] || !p->win_n || p->down || p->lv.fling) return;
  RFReading next = {0};
  RowCtx rc = {.app = app};
  RFListModel model = make_model(&rc);
  if (p->newest ? p->lv.pos > 2 : p->lv.pos < rf_list_max(&p->lv, &model, area_height(app)) - 2) {
    capture_reading(p, &next);
    if (!next.id[0]) return;
  }
  if (p->reading.inset == next.inset && !strcmp(p->reading.id, next.id)) return;
  if (rf_store_reading(&app->store,p->module,p->thread,&next,1)==SQLITE_OK) p->reading=next;
}

static void transcript_preferences(App *app,const RFRoute *route,const RFFloorPreferences *inherit)
{
  Pane *p=app->pane;
  if (!floor_controls(app)) return;
  RFFloorPreferences view=inherit ? *inherit : rf_floor_preferences(&app->store,p->thread);
  if (route) {
    if (route->params[RF_PARAM_TIER]) view.tier=(int)route->params[RF_PARAM_TIER];
    if (route->kind==LINK_CARD) view.tier=route->id[1][0]-'0';
    if (route->params[RF_PARAM_ORDER]) view.newest=route->params[RF_PARAM_ORDER]==2;
    if (route->params[RF_PARAM_ERRORS]) view.errors=route->params[RF_PARAM_ERRORS]==2;
  }
  p->newest=view.newest;
#ifdef RF_NOC_CLIENT
  if (app->networked && (view.tier!=rf_noc_tier(&app->store,p->thread) || view.errors==p->access.hide_errors ||
      p->access.tip || p->access.usage)) {
    p->tier_pending=view.tier;
    p->pending_errors=view.errors;
    p->projection_queued=1;
  }
#endif
}

static void open_detail(App *app)
{
  app->pane->motion=(ChatMotion){0};
  select_screen(app);
  draft_load(app);
  refresh_visible_detail(app);
  Pane *p = app->pane;
  if (p->count && rf_store_reading(&app->store, p->module, p->thread, &p->reading, 0) == SQLITE_OK)
    restore_reading(app, &p->reading);
}

/* Thread browsing: swap the detail list to the committed replies under the
 * root revealed by the reply inspector. The count and the window are small
 * index-local reads of committed SQLite state; the render loop never
 * fetches, parses or decodes thread relations itself. */
static void open_thread(App *app)
{
  app->pane->parent_pos = app->pane->lv.pos;
  capture_reading(app->pane, &app->pane->parent_anchor);
  (void)snprintf(app->pane->view_root, sizeof app->pane->view_root, "%s", app->pane->reply_root);
  app->pane->reply_open = 0;
  refresh_detail(app);
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  rf_list_scroll_to(&app->pane->lv, &model, area_height(app), INT_MAX);
  app->dirty = 1;
}

/* A compact transition owns a bounded snapshot, never a live row pointer. */
static void freeze_outgoing(App *app)
{
  Ghost *g = &app->ghost;
  g->view = live_view(app);
  g->floor_version=app->pane->chat_version;
  g->lv = app->pane->lv;
  g->lv.pos = list_display_pos(app);
  RFRange visible = rf_list_range(&g->lv, g->view.height, row_height(app), total_rows(app));
  RFRange span = rf_rows_span(g->view.rows.kind, (size_t)g->view.count, visible);
  g->view.rows = rf_rows_freeze(&g->rows, g->view.rows, span);
  (void)snprintf(g->title, sizeof g->title, "%s", app->pane->title);
  (void)snprintf(g->thread, sizeof g->thread, "%s", app->pane->thread);
  g->view.title = g->title;
  g->view.thread = g->thread;
  g->view.lv = &g->lv;
  g->lv.velocity = 0;
  g->lv.fling = 0;
  g->lv.bar = 0;
}

static void advance_push(App *app, unsigned ms)
{
  /* Show contact once even when refreshes straddle it. Never extend the
   * animation after a stall, or move the outgoing screen on the rebound. */
  if (!app->multi)
    app->slide = ms >= RF_PUSH_MS ? 0 : RF_PUSH_PHASES - (int)rf_motion_phase(ms,RF_PUSH_PHASES);
  if (ms >= RF_PUSH_MS) ms = RF_PUSH_MS;
  else if (app->enter_ms < RF_PUSH_TRAVEL_MS && ms >= RF_PUSH_TRAVEL_MS) ms = RF_PUSH_TRAVEL_MS;
  app->enter_ms = ms;
  rf_motion_push(ms,app->push_distance,app->strip_from,&app->strip_shift,&app->panel_gap);
  if (ms >= RF_PUSH_TRAVEL_MS) ghost_clear(&app->ghost);
  app->entering = ms < RF_PUSH_MS;
  app->dirty = 1;
}

/* A push from an ancestor replaces its descendants; a pop keeps the parent. */
static void mail_cleanup(RFMailView *m);
static int go(App *app, int next)
{
  if (next<HOME || next>LAST_DEPTH) return 0;
  Pane *leaf=&app->panes[app->leaf];
  if (leaf->workspace==MAIL_READ && (leaf->mail.pending || !mail_save(app,leaf))) return 0;
  Pane *list=list_owner(app);
  if (app->leaf >= LIST && next <= depth_of(app,list) && floor_list(list)) {
    Pane *active = app->pane;
    app->pane = list;
    int saved = draft_flush(app);
    app->pane = active;
    if (!saved) { app->dirty = 1; return 0; }
  }
  if (app->panes[app->leaf].screen == DETAIL) {
    Pane *active = app->pane;
    app->pane = &app->panes[app->leaf];
    if (!draft_flush(app)) { app->dirty = 1; return 0; }
    reader_close(&app->pane->reader);
    remember_reading(app);
    app->pane = active;
  }
  Pane *origin = app->pane;
  int from = pane_x(app,HOME);
  RFModule module = origin->module;
  int depth = depth_of(app,origin);
  int push = next > depth || (next == depth && origin->screen == DETAIL);
  /* A late worker outcome must not populate a replacement column. */
  int discarded = push ? next : next+1;
#ifdef RF_NOC_CLIENT
  if (discarded<=WORKSPACE_DEPTH && app->leaf>=WORKSPACE_DEPTH &&
      app->panes[LIST].module==RF_BUNK) bunk_purge_text(app);
#endif
  for (int i=discarded;i<=app->leaf;i++) {
    app->panes[i].picking=0;
    app->panes[i].mail.opening=NULL;
    mail_download_clear(&app->panes[i].mail.document);
    if (app->panes[i].module==RF_BUNK) bunk_clear(&app->panes[i].bunk);
  }
  if (app->leaf>=discarded && leaf->mail.token[0]) {
    leaf->mail.token[0]=0;
    reader_close(&leaf->reader);
  }
  if (app->mail_pending && depth_of(app,app->mail_pending) >= discarded) {
    app->mail_pending->mail.loading = 0;
    app->mail_pending = NULL;
  }
  boot("nav: %d->%d dir=%d\n", depth_of(app,origin), next, push ? 1 : -1);
#ifdef RF_HELM_MEDIA
  podcast_cancel_load(app);
#endif
  int private_pop=module==RF_BUNK && !push;
  cancel_navigation_motion(app);
  if (private_pop) memset(app->ghost.thread,0,sizeof app->ghost.thread);
  else if (!app->multi && app->animate_feedback) freeze_outgoing(app);
  app->resume_editor=NULL;
  stop_text(app);
  if (app->keyboard.owner) keyboard_tick(app,app->keyboard.started+app->keyboard.duration,1.);
  origin->hover = origin->pressed = ELEM_NONE;
  app->hovered = NULL;
  app->leaf = next;
  app->pane = &app->panes[next];
#ifdef RF_NOC_CLIENT
  if (!push && app->pane->floor_destination==LINK_STATS && app->pane->stats_ready &&
      !app->pane->stats_loading && app->noc &&
      !rf_store_same_version(app->pane->chat_version,rf_store_floor_version(&app->store)))
    app->pane->stats_loading=STATS_QUEUED;
#endif
  if (!push && next==CHAT_DEPTH && origin->module==RF_FLOOR &&
      app->panes[CHAT_DEPTH+1].floor_destination==LINK_STATS && app->panes[CHAT_DEPTH+1].stats_editor) {
    app->resume_editor=app->pane;
    app->panes[CHAT_DEPTH+1].stats_editor=0;
  }
  if (push) {
    free(app->pane->timeline.keys);
    rf_statistics_clear(&app->pane->stats);
    reader_close(&app->pane->reader);
    rf_session_clear(&app->pane->smodel);
    chat_clear(app->pane);
    mail_cleanup(&app->pane->mail);
    rf_markdown_clear(&app->pane->rec.document);
    free(app->pane->mail.rows);
#ifdef RF_HELM_MEDIA
    free(app->pane->media);
#endif
    memset(app->pane, 0, sizeof *app->pane);
    app->pane->screen = next == HOME ? HOME :
      next >= WORKSPACE_DEPTH && origin->workspace == CHAT_LIST ? DETAIL : LIST;
    app->pane->module = module;
    if (module==RF_FLOOR && app->pane->screen==DETAIL)
      app->pane->q.scope=list_owner(app)->q.scope;
  }
  reveal_leaf(app);
  app->dir = push ? 1 : -1;
  app->enter_ms = 0;
  app->room_transition = next == HOME || origin->screen == HOME;
  if (app->animate_feedback && !(private_pop && next == HOME)) {
    if (app->multi) app->strip_from = app->strip_shift = from - pane_x(app,HOME);
    if (push) {
      /* On a wide push the leading divider enters with its pane. */
      int travel = app->viewport_w - (app->multi ? next*pane_stride(app) - app->offset - PANE_DIVIDER : 0);
      app->push_distance = SDL_max(travel,app->strip_from);
      advance_push(app,0);
    } else {
      /* A private Back restores the parent without keeping its child. */
      if (!app->multi) app->slide = rf_motion_slide_phases(app->room_transition);
      app->entering = app->slide || app->strip_shift;
    }
  }
  app->slide_pending=app->entering && module==RF_BUNK && !app->room_transition;
  /* Show the same public artwork on the first full Home frame, with or
   * without an outgoing animation. The ambient clock keeps running. */
  app->factory_reveal = next==HOME && !app->multi;
  if (app->room_transition) wake_factory(app);
  app->enter_started = SDL_GetTicks();
  app->dirty = 1;
  return 1;
}

static int reveal_existing(App *app, Screen screen, RFModule module, const char *thread)
{
  int child = depth_of(app,app->pane)+1;
  if (child > app->leaf) return 0;
  Pane *pane = &app->panes[child];
  if (pane->screen != screen || pane->module != module || (thread && strcmp(pane->thread, thread)))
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
  if (item->doc_state!=RF_DOC_STALE) {
    snprintf(out,cap,"%s",item->preview);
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
static void show_quote(App *app, const char *id)
{
  int found = 0;
  RFEntry root;
  if (rf_store_entry_get(&app->store, app->pane->module, app->pane->thread,
                         id, &found, &root) != SQLITE_OK) {
    app->pane->notice = "Local database error";
  } else if (!found) {
    app->pane->notice = "Original message unavailable";
  } else {
    (void)snprintf(app->pane->reply_author, sizeof app->pane->reply_author, "%s",
                   root.author);
    (void)snprintf(app->pane->reply_root, sizeof app->pane->reply_root, "%s",
                   id);
    reply_project(&root, app->pane->reply_body, sizeof app->pane->reply_body);
    app->pane->reply_open = 1;
  }
  app->dirty = 1;
}

static void apply_theme(App *app, const RFTheme *theme)
{
  app->theme = theme;
#ifdef __IPHONEOS__
  rf_ios_window_theme(app->window, theme);
#endif
}

static const RFTheme *saved_theme(App *app)
{
  char choice[32];
  return rf_store_pref_get(&app->store,"ui.theme",choice,sizeof choice) == SQLITE_OK &&
    !strcmp(choice,"cleanroom") ? &rf_cleanroom : &rf_after_hours;
}

static void activate_control(App *app, int id);
static int open_unit_at(App *,const RFUnit *,RFDestination,int,const RFRoute *,const RFFloorPreferences *);
#include "participants.h"
#include "floor_actions.h"
#include "mail_compose.h"
#include "surface_motion.h"
#include "presentation_input.h"

static int open_unit_at(App *app,const RFUnit *u,RFDestination destination,int depth,
                        const RFRoute *route,const RFFloorPreferences *inherit)
{
  const char *thread=u->session_key[0] ? u->session_key : u->key;
  /* A queued job becoming a session replaces the current detail. */
  if (!go(app,depth)) return 0;
  Pane *p=app->pane;
  snprintf(p->thread,sizeof p->thread,"%s",thread);
  snprintf(p->title,sizeof p->title,"%s",u->title);
  snprintf(p->group,sizeof p->group,"%s",u->key);
  snprintf(p->participant,sizeof p->participant,"%s",u->participant);
  p->session_detail=1;
  p->session_managed=u->managed;
  p->lead_only=u->managed;
  p->scrubbing=p->seek_pending=0;
  p->request_only=!u->has_session;
  snprintf(p->request_id,sizeof p->request_id,"%s",u->has_request ? u->key : "");
  snprintf(p->agent_id,sizeof p->agent_id,"%s",u->agent);
  p->floor_destination=destination;
  strcpy(p->floor_id,destination==LINK_RUN ? u->run_id : u->request_id);
  if (p->session_managed && !p->request_only) {
    p->access=rf_floor_access(&app->store,p->thread);
    transcript_preferences(app,route,inherit);
  }
  open_detail(app);
  return 1;
}

static int open_unit(App *app,const RFUnit *u,RFDestination destination)
{ return open_unit_at(app,u,destination,CHAT_DEPTH,NULL,NULL); }

#ifdef RF_NOC_CLIENT
#include "bunk_input.h"
#endif

static void activate_control(App *app, int id)
{
  if (id == ELEM_NONE || id==ELEM_HEADING) return;
  if (id==ELEM_SYNC_CLOSE) {
    app->sync_open=0;
    app->factory_reveal=app->leaf==HOME || app->multi;
    app->dirty=1;
    return;
  }
  Pane *compose=app->pane;
  compose->composer_focus=0;
  if (id==ELEM_ATTACH || id==ELEM_LIBRARY || id==ELEM_FILE || id==ELEM_IMAGE_CANCEL) {
    compose->image_sources=compose->confirm_image=0;
    if (id!=ELEM_IMAGE_CANCEL) photo_begin(app,id==ELEM_ATTACH ? -1 : id==ELEM_FILE);
    app->dirty=1; return;
  }
  if (id==ELEM_REMOVE_IMAGE || id==ELEM_REVIEW_IMAGE) {
    if (!compose->photo_draft.key) return;
    if (id==ELEM_REVIEW_IMAGE) compose->review_image=1;
    else if (rf_photo_remove(&app->store,compose->thread,&compose->photo_draft)) {
      photo_draft_refresh(app); compose->notice=NULL;
    } else compose->notice="Could not remove photo";
    app->dirty=1; return;
  }
  if (id==ELEM_IMAGE_CONFIRM || (id==ELEM_QUEUE && compose->photo_draft.key)) {
    if (!compose->photo_draft.key || !compose_ready(app) || (id==ELEM_IMAGE_CONFIRM && !compose->confirm_image)) return;
    if (id==ELEM_QUEUE && !photo_available(app)) compose->confirm_image=1;
    else {
      compose->confirm_image=0;
      if (rf_photo_queue(&app->store,compose->thread,&compose->photo_draft)) {
        compose->photo_sent=SDL_GetTicks()+550;
        compose->notice=NULL;
        photo_draft_refresh(app); refresh_visible_detail(app);
      } else compose->notice="Photo not queued · check access and storage";
    }
    app->dirty=1; return;
  }
  if (id==ELEM_PHOTO_FIT) {
    photo_transform(&compose->zoom,0,0,0,0,0);
    app->dirty=1;
    return;
  }
  if (id==ELEM_PHOTO_DONE) {
    compose->zoom=(RFPhotoZoom){0};
    destroy_texture(compose->mail.image); compose->mail.image=NULL;
    app->pane->review_image=0;
    app->pane->photo[0]=0;
#ifdef RF_NOC_CLIENT
    app->pane->photo_source=0;
#endif
    app->dirty=1;
    return;
  }
  if (id==ELEM_GRAB) { sheet_resize(app,0); return; }
#ifdef RF_HELM_MEDIA
  if (app->pane->rec.confirm) { rec_confirm_action(app,id); return; }
  if (app->pane->video_dialog) { video_dialog_action(app,id); return; }
  if (id==ELEM_PLAYER_DONE) { player_done(app); return; }
  if (id==ELEM_MEDIA_NOW) {
    if (app->media_count) player_present(app);
    return;
  }
#endif
  if (app->pane->failed_operation[0]) {
    Pane *p=app->pane;
#ifdef RF_NOC_CLIENT
    if (id==ELEM_SEND_RETRY || id==ELEM_SEND_DELETE) {
      int discard=id==ELEM_SEND_DELETE;
      int ok=(discard || app->networked) && rf_noc_failed_send(&app->store,p->module,p->thread,p->failed_operation,discard);
      if (ok && discard) chat_removed(app,p->failed_operation);
      p->notice=ok ? NULL : "Message changed or action unavailable";
      refresh_visible_detail(app);
    }
#endif
    p->failed_operation[0]=0;
    app->dirty=1;
    return;
  }
  if (floor_list(app->pane) && (id>=ELEM_STATUS_BASE || *app->pane->goal_action.selection)) {
    goal_status_action(app,id);
    return;
  }
  if (app->pane->cancel_armed) {
    Pane *p=app->pane;
    p->cancel_armed=0;
    if (id==ELEM_CANCEL_GOAL && p->can_cancel && !strcmp(p->request_id,p->cancel_target)) tool_action(app,2);
    p->cancel_target[0]=0;
    app->dirty=1;
    return;
  }
  if (id == ELEM_SYNC) {
    suspend_editor(app);
#ifdef RF_HELM_MEDIA
    app->youtube_sync.state=NULL;
#endif
    app->sync_open=app->dirty=1;
    app->sync_details=0;
    app->sync_pressed=0;
    return;
  }
  if (id == ELEM_FINISH) {
    apply_theme(app, app->theme == &rf_after_hours ? &rf_cleanroom : &rf_after_hours);
    if (rf_store_pref_set(&app->store,"ui.theme",app->theme == &rf_cleanroom ? "cleanroom" : "after-hours") != SQLITE_OK)
      app->pane->notice = "Theme changed for this session only";
    wake_factory(app);
    if (app->animate_feedback) {
      app->fade = RF_THEME_PHASES;
      app->fade_started = SDL_GetTicks();
    }
    app->dirty = 1;
    return;
  }
  Pane *list = app->pane;
  if (goal_action(app,id) || floor_action(app,id)) return;
  if (pane_layer(list)==PRESENT_MENU && id!=ELEM_LIST_DISMISS) {
    RFMenuItem items[RF_ROOT_LIMIT];
    RFMenu menu=floor_menu(list,items);
    if (!menu_choose(&menu,id-menu_base(list)) || !menu.dismiss) return;
  }
  if (list->list_menu) {
    list->list_menu = ELEM_NONE;
    app->dirty = 1;
    if (floor_controls(app)) {
      if (id==ELEM_SHOW_OPTION) {
        floor_change(app,0,!list->access.hide_errors,0);
        if (list->tier_pending) {
          list->pending_errors=list->access.hide_errors;
          if (!rf_floor_save_preferences(&app->store,list->thread,0,-1,list->pending_errors)) list->notice="Could not save error setting";
        }
      }
      else if (id==ELEM_SHOW_OPTION+1) tool_action(app,5);
      else if (id==ELEM_SORT_OPTION+!list->newest) activate_control(app,ELEM_ORDER);
      return;
    }
    if (id >= ELEM_SORT_OPTION && id <= ELEM_SORT_OPTION + RF_SORT_OLDEST) {
      RFSessionSort sort = (RFSessionSort)(id - ELEM_SORT_OPTION);
      if (sort == list->q.sort) return;
      list->q.sort = sort;
    } else if (id==ELEM_SHOW_OPTION || id==ELEM_SHOW_OPTION+1) {
      int unread=id-ELEM_SHOW_OPTION;
      if (unread==list->q.unread) return;
      list->q.unread=unread;
    } else return;
    sessions_rebuild(app);
    rf_list_reset(&list->lv);
    return;
  }
  RFReader *reader = &app->pane->reader;
  if (reader->text && !app->pane->mail.token[0]) {
    if (id==ELEM_FILE_PREV || id==ELEM_FILE_NEXT) {
      if (reader_file_page(reader,reader->page+(id==ELEM_FILE_NEXT ? 1 : -1))) {
        compose->presentation.touch=(RFTouch){0}; app->dirty=1;
      }
      return;
    }
    if (id == ELEM_QUOTE) show_quote(app, reader->quote);
    if (id == ELEM_CLOSE_TEXT || id == ELEM_QUOTE) reader_close(reader);
    app->dirty = 1;
    return;
  }
  Pane *detail = app->pane;
  if (id>=ELEM_FLAGS && id<ELEM_FLAGS+WIN_ROWS && detail->screen==DETAIL && !pane_layer(detail)) {
    int slot=id-ELEM_FLAGS;
    if (slot>=detail->win_n || !detail->flags[slot].grouped) return;
    reader->text=rf_chat_readers(&app->store,detail->module,detail->thread,detail->view_root,detail->win_entries+slot);
    if (reader->text) suspend_editor(app);
    app->dirty=1;
    return;
  }
  if (floor_controls(app) && !pane_layer(detail) && id==ELEM_VIEW) {
    suspend_editor(app);
    detail->list_menu=id;
    detail->menu_focus=detail->newest;
    app->dirty=1;
    return;
  }
  if (detail->tier_open || (floor_controls(app) && !pane_layer(detail) && id>=ELEM_TIER1 && id<=ELEM_TIER4)) {
    detail->tier_open = 0;
    int tier = id - ELEM_TIER1 + 1;
    if (tier >= 1 && tier <= 4 && tier != detail->tier) {
#ifdef RF_NOC_CLIENT
      char value[] = { (char)('0' + tier), 0 };
      if (rf_noc_worker_action(app->noc,detail->activity_line && tier==2 ? "expand" : "tier",detail->thread,value)) {
        detail->tier_pending = tier;
        detail->pending_errors=!detail->access.hide_errors;
        detail->notice = "Loading transcript…";
        if (floor_controls(app) && !rf_floor_save_preferences(&app->store,detail->thread,tier,-1,-1))
          detail->notice="Could not save tier";
      } else detail->notice = "Busy — try changing tier again";
#endif
    }
    app->dirty = 1;
    return;
  }
  if (detail->stats_open && (detail->floor_destination!=LINK_STATS || id!=ELEM_BACK || detail->stats_menu)) {
    dashboard_action(app,id); return;
  }
  if (id == ELEM_MENU_CLOSE) {
    detail->more_open = detail->agents_open = detail->cancel_armed = 0;
    rf_session_clear(&detail->smodel);
    app->dirty = 1;
    return;
  }
  if (detail->agents_open) {
    if (id>=ELEM_AGENT) {
      int slot=id==ELEM_AGENT ? 0 : detail->agent_first+id-ELEM_AGENT;
      if (slot<detail->agent_count) select_agent(app,slot,1);
    }
    app->dirty = 1;
    return;
  }
  if (app->pane->reply_open) {
    if (id == ELEM_REPLYCLOSE) {
      app->pane->reply_open = 0;
      app->dirty = 1;
    } else if (id==ELEM_QUOTE_TEXT) {
      /* Never feed a quoted preview back through the authored parser. */
      app->dirty=1;
      if (floor_chat(detail)) {
        RFStoreVersion version=rf_store_floor_version(&app->store);
        if (!rf_store_same_version(detail->chat_version,version)) return;
        reader->version=version;
      }
      reader->text=sqlite3_mprintf("%s",app->pane->reply_body);
    } else if (id == ELEM_THREADOPEN) {
      open_thread(app);
    }
    return;
  }
  if (app->pane->picker_view) {
    if (id == ELEM_PICKERCLOSE) { picker_close(app); return; }
    if (id==ELEM_STICKER_TAB || id==ELEM_EMOJI_TAB) picker_tab(app,id==ELEM_EMOJI_TAB ? 2 : 1);
    else if (id>=ELEM_ROWS+RF_PAGE_MAX) {
      int i=id-ELEM_ROWS-RF_PAGE_MAX;
      if (i<app->pane->picker_packs_n && !app->pane->picker_packs[i].imported)
        picker_fetch(app,"import-pack",app->pane->thread,app->pane->picker_packs[i].id);
    } else if (id>=ELEM_ROWS) picker_attach(app,(size_t)(id-ELEM_ROWS));
    return;
  }
  if (app->pane->screen == HOME) {
    if (id == ELEM_FLOOR || id == ELEM_MESS || (id==ELEM_REC && app->networked) ||
        (id==ELEM_BUNK && room_count(app)>RF_ROOM_BUNK)) {
      RFModule module = id==ELEM_BUNK ? RF_BUNK : id==ELEM_REC ? RF_REC : id == ELEM_FLOOR ? RF_FLOOR : RF_MESS;
      if (module!=RF_BUNK && reveal_existing(app, LIST, module, NULL)) return;
      if (!go(app, LIST)) return;
      app->pane->module = module;
      if (module == RF_BUNK) {
        app->pane->workspace=BUNK_VIEW;
        app->pane->bunk.kind=LINK_BUNK;
      }
      if (module==RF_FLOOR && app->networked) {
        app->pane->workspace=FLOOR_MENU;
        app->pane->q.scope=RF_SCOPE_MENU;
      }
      if (module == RF_MESS) app->pane->workspace = MESS_MENU;
      if (module == RF_REC) {
#ifdef RF_HELM_MEDIA
        app->pane->workspace = REC_MEDIA;
        app->pane->media_route = LINK_REC;
        strcpy(app->pane->title,"REC");
#else
        app->pane->workspace = REC_SOURCES;
#endif
      }
      select_screen(app);
      refresh_list(app);
      return;
    }
    return;
  }
  if (app->pane->workspace==FLOOR_MENU && id!=ELEM_BACK) {
    int row=id-ELEM_ROWS;
    if (row<0 || row>=(int)SDL_arraysize(floor_collections)) return;
    RFSessionScope scope=floor_collections[row].scope;
    const Pane *child=cell_destination(app,app->pane);
    if (child && child->q.scope==scope) { reveal_leaf(app); return; }
    if (!go(app,WORKSPACE_DEPTH)) return;
    app->pane->q.scope=scope;
    strcpy(app->pane->title,floor_collections[row].title);
    select_screen(app);
    refresh_list(app);
    draft_load(app);
    return;
  }
#ifdef RF_NOC_CLIENT
  if (app->pane->module==RF_BUNK && id!=ELEM_BACK) { bunk_activate(app,id); return; }
  if (app->pane->module==RF_REC && id!=ELEM_BACK) { rec_activate(app,id); return; }
#endif
  /* @relation(RF-SW-HELM-006, scope=line, role=Implementation) */
  if (app->pane->screen == LIST && app->pane->module == RF_MESS) {
    Pane *list = app->pane;
    RFMailView *m = &list->mail;
    RFWorkspace w = list->workspace;
    int depth = depth_of(app,list);
#ifdef RF_NOC_CLIENT
    if (w==MAIL_READ && mail_activate(app,id)) return;
#endif
    if (id >= ELEM_ROWS && w != CHAT_LIST) {
      int i = id - ELEM_ROWS;
      if (i >= list->count || m->loading || w == MAIL_READ) return;
      if (w==MESS_MENU) {
        if (!go(app,depth+1)) return;
        if (i<CHAT_DESTINATIONS) {
          app->pane->workspace=CHAT_LIST;
          strcpy(app->pane->service,chat_destinations[i].scope);
          refresh_list(app);
        } else if (i-CHAT_DESTINATIONS<m->count) {
          const RFInbox *box=&m->inboxes[i-CHAT_DESTINATIONS];
          RFMailView *child=&app->pane->mail;
          child->local=box->local;
          strcpy(child->query.account,box->account);
          strcpy(child->query.folder,box->folder);
          strcpy(child->folder_name,box->title);
          mail_request(app,MAIL_LIST,"");
        } else mail_request(app,MAIL_ACCOUNTS,"");
      } else if (m->status || i >= m->count) {
        if (m->status || !m->next[0] || i!=m->count) return;
        if (app->leaf > depth && !go(app,depth)) return;
        mail_request(app,w,m->next);
      } else {
        if (!go(app,depth+1)) return;
        RFMailView *child=&app->pane->mail;
        child->query=m->query;
        child->local=w==MAIL_ACCOUNTS ? m->rows[i].local : m->local;
        if (w==MAIL_LIST) { child->unread=m->rows[i].unread; list->notice=NULL; }
        if (w==MAIL_ACCOUNTS) {
          strcpy(child->query.account,m->rows[i].id);
          strcpy(child->folder_name,m->rows[i].title);
        }
        if (w==MAIL_FOLDERS) {
          snprintf(child->folder_name,sizeof child->folder_name,"%s",m->rows[i].title);
          snprintf(child->query.folder,sizeof child->query.folder,"%s",m->rows[i].id);
        }
        RFWorkspace target = w==MAIL_ACCOUNTS ? MAIL_FOLDERS :
          w==MAIL_FOLDERS ? MAIL_LIST : MAIL_READ;
        mail_request(app,target,w==MAIL_LIST ? m->rows[i].id : "");
      }
      select_screen(app);
      app->dirty = 1;
      return;
    }
  }
  if (id == ELEM_BACK) {
    Screen last = app->pane->screen;
    if (last == DETAIL && app->pane->view_root[0]) {
      /* Leave thread browsing for the conversation history. */
      app->pane->view_root[0] = '\0';
      refresh_detail(app);
      rf_list_reset(&app->pane->lv);
      if (!restore_reading(app, &app->pane->parent_anchor))
        app->pane->lv.pos = app->pane->parent_pos;
      return;
    }
    if (!go(app, depth_of(app,app->pane)-1)) return;
    select_screen(app);
    return;
  }
  if (app->pane->screen == DETAIL) {
    if (floor_controls(app) && (id==ELEM_AGENTS || (id==ELEM_MORE && !detail->can_wrap && !detail->can_cancel))) return;
    if (id == ELEM_MORE || id == ELEM_AGENTS) {
      suspend_editor(app);
      detail->more_open = id == ELEM_MORE;
      detail->agents_open = id == ELEM_AGENTS;
      detail->expanded=0;
      detail->presentation.touch=(RFTouch){0};
      if (detail->agents_open) load_agents(app);
      app->dirty = 1;
      return;
    }
    if (id==ELEM_TOOL0+3 && detail->session_managed) {
      if (detail->access.root) open_statistics(app,NULL);
      return;
    }
    if (id == ELEM_TIER || id == ELEM_ORDER || id == ELEM_TOOL0 + 3) {
      suspend_editor(app);
      if (id == ELEM_TIER) {
        detail->tier_open = 1;
        detail->menu_focus=detail->tier>0 ? detail->tier-1 : 0;
      } else if (id == ELEM_ORDER) {
        detail->more_open=0;
        detail->newest = !detail->newest;
        if (floor_controls(app) && !rf_floor_save_preferences(&app->store,detail->thread,0,detail->newest,-1))
          detail->notice="Could not save order";
        detail->motion=(ChatMotion){0};
        detail->win_n = 0;
        rf_list_reset(&detail->lv);
        refresh_visible_detail(app);
        RowCtx rc = { .app = app };
        RFListModel model = make_model(&rc);
        rf_list_scroll_to(&detail->lv, &model, area_height(app), detail->newest ? 0 : INT_MAX);
      } else {
        rf_statistics_clear(&detail->stats);
        detail->stats_open = 1;
        detail->stats_scroll = detail->stats_scope = detail->stats_ready = detail->stats_tab = 0;
        detail->stats_menu=detail->stats_coverage=0;
        detail->bucket = detail->span = detail->stats_model = -1;
        snprintf(detail->stats_key,sizeof detail->stats_key,"%s",detail->thread);
#ifdef RF_NOC_CLIENT
        detail->stats_loading = rf_noc_worker_action(app->noc, "statistics", detail->stats_key, NULL);
#endif
      }
      app->dirty = 1;
      return;
    }
    if (id >= ELEM_TOOL0 && id < ELEM_TOOL0 + 6) {
      detail->more_open=0;
      if (id==ELEM_TOOL0+2) {
        if (detail->can_cancel && detail->request_id[0]) {
          detail->cancel_armed=1;
          snprintf(detail->cancel_target,sizeof detail->cancel_target,"%s",detail->request_id);
        }
      } else tool_action(app, id - ELEM_TOOL0);
      app->dirty=1;
      return;
    }
    if (id == ELEM_MESS_READ) {
#ifdef RF_NOC_CLIENT
      if (mess_actions(app) && detail->read_target[0] && app->noc) {
        detail->notice = rf_noc_worker_action(app->noc,"mess-read",detail->thread,detail->read_target)
          ? "Sending public and private receipts…" : "Busy — tap Read to try again";
        app->dirty = 1;
      }
#endif
      return;
    }
    if (id == ELEM_PICKER || id == ELEM_PICKERCLEAR) {
      if (detail->photo_draft.key || detail->picking) return;
      if (id == ELEM_PICKERCLEAR) {
        app->pane->artwork[0] = '\0';
        app->pane->notice = "Sticker cleared";
        draft_flush(app);
      } else {
#ifdef __IPHONEOS__
        suspend_editor(app);
#endif
        picker_open(app);
      }
      app->dirty = 1;
      return;
    }
  }
  if (id == ELEM_COMPOSER || id == ELEM_QUEUE) {
    if (compose->photo_draft.key || compose->picking) return;
    if (id==ELEM_QUEUE && compose->photo_sent && !SDL_TICKS_PASSED(SDL_GetTicks(),compose->photo_sent)) return;
    compose->photo_sent=0;
    if (id == ELEM_COMPOSER) {
      if (compose->module==RF_MESS && app->networked && !compose->can_queue) return;
      start_text(app, composer_box(app));
      app->pane->writing = 1;
    } else if (id == ELEM_QUEUE && compose_ready(app)) {
      if (queue_draft(app)) {
        app->pane->notice = NULL;
        stop_text(app);
        app->pane->writing = 0;
        if (floor_list(app->pane)) {
          app->pane->goal_open=0;
          app->pane->roots.count=0;
          app->pane->notice = "Goal queued locally";
        }
        else refresh_visible_detail(app);
        /* A standalone sticker never consumes the text/inline emoji draft. */
        if (!app->pane->artwork[0]) {
          app->pane->draft[0] = '\0';
          app->pane->emoji_n = 0;
        }
        app->pane->composing = 0;
        app->pane->artwork[0] = '\0';
        draft_flush(app);
      } else {
        app->pane->notice = "Could not queue locally";
      }
      app->dirty = 1;
    }
    return;
  }
  if (app->pane->screen == DETAIL) {
    /* A timeline preview opens the full committed body on demand. */
    int i = id - ELEM_ROWS;
    if (i >= 0) {
      Pane *p = app->pane;
      int floor=p->module==RF_FLOOR;
      RFStoreVersion version=floor ? rf_store_floor_version(&app->store) : (RFStoreVersion){0};
      if (floor && !rf_store_same_version(p->chat_version,version)) {
        app->dirty=1;
        return;
      }
      if ((long)i >= p->count) {
        size_t q = (size_t)(i-p->count);
        if (q < p->pending_n) {
          const RFSend *send=&p->win_pending[p->pending_n-1-q];
          if (send->status==RF_FAILED && app->networked) {
            suspend_editor(app);
            p->failed_image=send->photo;
            strcpy(p->failed_operation,send->operation);
            app->dirty=1;
            return;
          }
          if (!floor) return;
          suspend_editor(app);
          if (send->photo) return;
          reader->text = sqlite3_mprintf("%s",send->text);
          if (reader->text) {
            reader->version=version;
            snprintf(reader->pending_operation,sizeof reader->pending_operation,"%s",send->operation);
          }
          app->dirty = 1;
        }
        return;
      }
      long slot = p->count - 1 - i - p->win_first;
      if (slot < 0 || slot >= p->win_n) return;
      const RFEntry *item = &p->win_entries[slot];
      if (item->redacted) return;
      /* An event reached through the room and the thread has one URL. */
      snprintf(p->selection_root,sizeof p->selection_root,"%s",*p->view_root ? p->view_root : item->thread_root);
      if (!p->open_body && p->module == RF_MESS && item->media_available && chat_art(item)) {
        suspend_editor(app);
        p->zoom=(RFPhotoZoom){0};
        snprintf(p->photo,sizeof p->photo,"%s",item->id);
#ifdef RF_NOC_CLIENT
        char key[MEDIA_KEY_SIZE];
        int slot=rf_media_key_of(key,sizeof key,p->thread,item->id,-1) ? -1 : media_cache_find(app,key);
        p->photo_source=slot>=0 ? app->media_photo_source[slot] : 0;
        /* Draw the preview immediately; only a large or not-yet-decoded
         * image needs a second decode, from the same offline cache row. */
        if (app->noc && (slot<0 || app->media_w[slot]>=RF_CHAT_EDGE || app->media_h[slot]>=RF_CHAT_EDGE) &&
            !rf_media_key_of(key,sizeof key,p->thread,item->id,RF_PHOTO_FULL) && media_cache_find(app,key)<0)
          rf_noc_worker_media_request(app->noc,p->thread,item->id,RF_PHOTO_FULL);
#endif
        app->dirty = 1;
        return;
      }
      if (p->session_managed && !strcmp(item->card,"thinking")) return;
      const char *split = p->module == RF_FLOOR && item->origin[0] ? strchr(item->id,'/') : NULL;
      if (floor && agent_activity(item)) {
        if (group_view(p) && p->tier==1 && !p->tier_pending && !*item->origin) {
          p->activity_line=item->key.time;
          activate_control(app,ELEM_TIER2);
          if (p->tier_pending!=2) p->activity_line=0;
        }
        return;
      }
      if (floor && delegation_card(item)) {
        follow_delegation(app,item);
        return;
      }
      if (floor && !strcmp(item->card,"usage")) {
        snprintf(p->card_owner,sizeof p->card_owner,"%.64s:%.48s",split ? item->origin : p->thread,split ? split+1 : item->id);
        floor_open(app,FLOOR_INFO,0);
        if (p->panel.count) return;
        floor_close(app);
      }
      reader->text=rf_store_reader_body(&app->store,p->module,split ? item->origin : p->thread,
                                        p->view_root,split ? split+1 : item->id);
      if (reader->text && !*reader->text && p->module == RF_FLOOR && item->doc_state==RF_DOC_STALE) {
        sqlite3_free(reader->text);
        reader->text = sqlite3_mprintf("%s\n%s",item->author,item->context);
      }
      if (reader->text && (!entry_document(app,&reader->doc,item,reader->text,app->width,0) ||
          (floor && !rf_store_same_version(version,rf_store_floor_version(&app->store)))))
        reader_close(reader);
      if (!reader->text) p->notice = "Message unavailable";
      else {
        suspend_editor(app);
        snprintf(reader->selection,sizeof reader->selection,"%s",split ? split+1 : item->id);
        snprintf(reader->source,sizeof reader->source,"%s",split ? item->origin : p->thread);
        reader->source_tier=p->tier;
        heading_copy(reader->sender,floor && *item->speaker ? item->speaker : item->author);
        reader->state=item->doc_state;
        reader->version=version;
#ifdef RF_NOC_CLIENT
        if (split) reader->source_tier=rf_noc_tier(&app->store,item->origin);
#endif
        snprintf(reader->quote, sizeof reader->quote, "%s", item->reply_to);
      }
      app->dirty = 1;
    }
    return;
  }
  if (sessions_mode(app)) {
    if (id==ELEM_VIEW && !list->search_on) {
      suspend_editor(app);
      list->list_menu=id;
      list->menu_focus=(int)list->q.sort;
      app->dirty=1;
      return;
    }
    if (id==ELEM_FIND || (id==ELEM_CLEAR_SEARCH && list->search_on)) {
      stop_text(app);
      if (id==ELEM_FIND) list->search_on=!list->search_on;
      list->search[0]=0;
      if (list->search_on) start_text(app,search_box(app));
      sessions_rebuild(app);
      rf_list_reset(&list->lv);
      app->dirty = 1;
      return;
    }
    if (id == ELEM_SEARCH) {
      start_text(app, search_box(app));
      return;
    }
  }
  if (id >= ELEM_ROWS) {
    int i = id - ELEM_ROWS;
    if (sessions_mode(app)) {
      if (i < 0 || (size_t)i >= app->pane->smodel.count) return;
      const RFUnit *u = &app->pane->smodel.units[i];
      const char *thread = u->session_key[0] ? u->session_key : u->key;
      if (reveal_existing(app, DETAIL, app->pane->module, thread)) return;
      open_unit(app,u,*u->request_id ? LINK_JOB : *u->run_id ? LINK_RUN : LINK_SESSION);
      return;
    }
    prepare_rows(app);
    int idx = rf_rows_slot(row_source(app), i);
    if (idx < 0) return;
    const RFThread *row = &app->pane->win_threads[idx];
    if (reveal_existing(app, DETAIL, app->pane->module, row->id)) return;
    if (!go(app, depth_of(app,app->pane)+1)) return;
    (void)snprintf(app->pane->thread, sizeof app->pane->thread, "%s", row->id);
    char name[RF_TITLE_SIZE];
    (void)snprintf(app->pane->title, sizeof app->pane->title, "%s", conversation_name(row,name));
    open_detail(app);
  }
}

#ifdef RF_NOC_CLIENT
#include "navigation.h"
#endif
#include "document_input.h"

static void click(App *app, int x, int y)
{
  activate_control(app, hit(app, x, y));
}

static void pointer(App *app, int event, int x, int y, int mouse)
{
  boot("ptr: ev=%d x=%d y=%d mouse=%d\n", event, x, y, mouse);
  Pane *owner=app->pane;
  RFPresentation *layer=&owner->presentation;
  int surface=pane_layer(owner) || owner->screen==HOME;
  Uint32 now=app->touch_time ? app->touch_time : SDL_GetTicks();
  if (event == 0) {
    app->pane->down = 1;
    app->pane->dragged = 0;
    app->pane->y_down = y;
    app->pane->y_last = y;
    owner->stop_coast=!mouse && (surface ? layer->touch.view.fling : owner->lv.fling);
    if (owner->bunk.agenda.moving && y>=list_top(app)) {
      owner->bunk.agenda.moving=0;
      owner->stop_coast=app->dirty=1;
    }
    if (surface) surface_press(app,layer,y,now);
    else rf_list_press(&owner->lv,owner->lv.pos,now);
    int id = hit(app, x, y);
    document_press(app,x,y,id);
    app->pane->sheet_drag=id==ELEM_GRAB;
    if (id != app->pane->pressed) {
      app->pane->pressed = id;
      app->dirty = 1;
    }
  } else if (event == 1) {
    if (app->pane->down &&
        (surface ||
         (app->pane->y_down >= list_top(app) && app->pane->y_down < footer_top(app)))) {
      if (!app->pane->dragged && abs(y - app->pane->y_down) > 5) {
        app->pane->dragged = 1;
        if (app->pane->pressed != ELEM_NONE) {
          app->pane->pressed = ELEM_NONE;
          app->dirty = 1;
        }
      }
      if (app->pane->dragged && surface) {
        if (!owner->sheet_drag) surface_move(app,layer,y,now);
      } else if (app->pane->dragged) {
        RowCtx rc = { .app = app };
        RFListModel model = make_model(&rc);
        rf_list_move(&app->pane->lv, app->pane->y_last - y, &model,
                     list_height(app), now);
        app->dirty = 1;
      }
      app->pane->y_last = y;
    } else if (!app->pane->down && mouse) {
      int id = hit(app, x, y);
      if (id != app->pane->hover) {
        if (id == ELEM_MESS || id == ELEM_FLOOR || id == ELEM_REC || id == ELEM_BUNK) wake_factory(app);
        app->pane->hover = id;
        app->dirty = 1;
      }
    }
  } else if (event == 2 && app->pane->down) {
    app->pane->down = 0;
    int id = hit(app, x, y);
    if (surface) surface_release(app,layer,now);
    if (!owner->dragged && !surface && !mouse) {
      RowCtx rc={.app=app};
      RFListModel model=make_model(&rc);
      rf_scroll_release(&owner->lv,rf_list_max(&owner->lv,&model,list_height(app)),now);
      owner->tick_last=SDL_GetTicks();
    }
    if (!owner->dragged && owner->stop_coast) {
      owner->pressed=ELEM_NONE;
      owner->tap.serial=0;
      app->dirty=1;
      return;
    }
    if (!app->pane->dragged) {
      int activate = id != ELEM_NONE && id == app->pane->pressed;
      if (app->animate_feedback && activate) {
        app->pane->pop_id = id;
        app->pane->pop_age = 0;
        app->pane->pop_started = SDL_GetTicks();
      }
      app->pane->pressed = ELEM_NONE;
      app->pane->hover = mouse ? id : ELEM_NONE;
      app->dirty = 1;
#ifdef __IPHONEOS__
      if (!(id>=ELEM_FLAGS && id<ELEM_FLAGS+WIN_ROWS) && !pane_layer(app->pane) && app->pane->writing && has_composer(app->pane) &&
          y >= list_top(app) && y < composer_box(app).y && id != ELEM_PICKER && id != ELEM_MESS_READ) {
        stop_text(app);
        return;
      }
#endif
      if (activate && !surface && floor_controls(app) && id>=ELEM_ROWS && floor_badge_select(app,id-ELEM_ROWS,x,y)) return;
      if (document_release(app,x,y,id)) return;
      /* Captions and their Read more affordance open the document;
       * an explicit tap in the media region still opens the photo. */
      Pane *p=app->pane;
      if (activate && p->screen==DETAIL && id>=ELEM_ROWS && !pane_layer(p)) {
        long slot=p->count-1-(id-ELEM_ROWS)-p->win_first;
        if (slot>=0 && slot<p->win_n) {
          RFMarkdown *d=p->documents+slot;
          if (d->serial && d->frame==app->frame && y>=d->box.y+d->box.h) {
            p->open_body=1;
            activate_control(app,id);
            p->open_body=0;
            return;
          }
        }
      }
      if (activate && id==dismiss_id(app->pane)) dismiss_presentation(app,id,SDL_GetTicks());
      else if (activate) activate_control(app,id);
    } else if (surface) {
      if (app->pane->sheet_drag) sheet_resize(app,y-app->pane->y_down);
      else if (pane_layer(owner)==PRESENT_PHOTO && !owner->review_image && owner->zoom.scale<=1 &&
               owner->y_down>=NAV_BAR_H && y-owner->y_down>48)
        dismiss_presentation(app,ELEM_PHOTO_DONE,now);
    } else {
      /* Release: hand the position to the physics loop as a fling, or let
       * the spring pull an overscrolled list back to its ends. */
      RowCtx rc = { .app = app };
      RFListModel model = make_model(&rc);
      rf_scroll_release(&owner->lv,rf_list_max(&owner->lv,&model,list_height(app)),now);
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

#include "photo_gesture.h"

static void cancel_pointer(App *app)
{
  RFPhotoZoom *z=&app->panes[app->leaf].zoom;
  z->count=z->drag=z->claimed=0;
#ifdef RF_HELM_MEDIA
  app->player.pressed=0;
#endif
  app->sync_pressed=0;
  app->finger_active=0;
  app->touch_time=0;
  if (app->overlay.touch.down) app->overlay.touch=(RFTouch){0};
  if (app->captured) {
    Pane *owner=app->captured;
    if (owner->scrubbing) {
      owner->scrubbing=owner->seek_pending=0;
    } else if (owner->presentation.touch.down) {
      owner->presentation.touch.view.velocity=owner->presentation.touch.view.sample=0;
      surface_release(app,&owner->presentation,SDL_GetTicks());
    } else if (owner->screen!=HOME && !pane_layer(owner)) {
      Pane *saved=app->pane;
      app->pane=owner;
      RowCtx rc={.app=app};
      RFListModel model=make_model(&rc);
      owner->lv.velocity=owner->lv.sample=0;
      owner->tick_last=SDL_GetTicks();
      rf_scroll_release(&owner->lv,rf_list_max(&owner->lv,&model,list_height(app)),owner->tick_last);
      app->pane=saved;
    }
    app->captured->down = 0;
    app->captured->pressed = ELEM_NONE;
    app->captured = NULL;
    app->dirty = 1;
  }
  app->gesture = 0;
}

#ifdef RF_NOC_CLIENT
#include "photo_refresh.h"
#endif

/* Lock the axis once past slop. A vertical drag stays with its original pane
 * even if the pointer crosses a boundary; a horizontal drag never clicks. */
static void route_pointer(App *app, int event, int x, int y, int mouse)
{
  if (app->captured && app->captured->scrubbing &&
      (app_layer(app) || pane_layer(app->captured) || app->captured->presentation.moving)) {
    cancel_pointer(app);
    return;
  }
#ifdef RF_HELM_MEDIA
  if (app->player.open && app->player.pressed==ELEM_MEDIA_SEEK && event) {
    player_pointer(app,event,x,y);
    app->overlay.touch.down=0;
    return;
  }
#endif
  if (app_layer(app)) {
    if (app->overlay.moving) return;
    RFTouch *t=&app->overlay.touch;
    Uint32 now=app->touch_time ? app->touch_time : SDL_GetTicks();
    if (!event) surface_press(app,&app->overlay,y,now);
    else if (t->down) {
      if (y!=t->last && (t->dragged || abs(y-t->start)>5)) surface_move(app,&app->overlay,y,now);
      if (event==2) surface_release(app,&app->overlay,now);
      if (t->dragged || t->stop) {
        app->sync_pressed=0;
#ifdef RF_HELM_MEDIA
        app->player.pressed=0;
#endif
        return;
      }
    }
#ifdef RF_HELM_MEDIA
    if (app->player.open) { player_pointer(app,event,x,y); return; }
#endif
    RFControls pass={.x=x,.y=y};
    sync_dialog(app,&pass);
    if (event==0) app->sync_pressed=pass.result;
    if (event==2) {
      if (pass.result && pass.result==app->sync_pressed) {
        if (pass.result==ELEM_SYNC_CLOSE) dismiss_presentation(app,pass.result,SDL_GetTicks());
#ifdef RF_NOC_CLIENT
        else if (pass.result>=ELEM_SYNC_CONTENT && pass.result<=ELEM_SYNC_PROVIDER)
          sync_toggle(app,pass.result,pass.frame);
#endif
#ifdef RF_IOS_ACCOUNT
        else if (pass.result==ELEM_ACCOUNT) app->edit_account=1;
#endif
      }
      app->sync_pressed=0;
    }
    if (event!=1) app->dirty=1;
    return;
  }
  if (mouse) {
    app->mouse_x=x; app->mouse_y=y;
    if (photo_mouse(app,event,x,y)) return;
  }
  if (event == 0 && app->captured) return;
  Pane *target = event == 0 || (!app->captured && event == 1)
    ? pane_at(app, x) : app->captured;
  if (event==0) {
    for (int i=LIST;i<=app->leaf;++i) {
      Pane *owner=&app->panes[i];
      if (target!=owner && pane_layer(owner)==PRESENT_MENU) {
        app->pane=owner;
        dismiss_presentation(app,ELEM_LIST_DISMISS,SDL_GetTicks());
        app->pane=&app->panes[app->leaf];
        return;
      }
    }
  }
  if (mouse && (event == 0 || (!app->captured && event == 1))) {
    if (target != app->hovered) clear_hover(app);
    app->hovered = target;
  }
  if (!target || target->presentation.moving) return;
  app->pane = target;
  int local_x = x - pane_x(app, depth_of(app,target));
  if (event == 0) {
    app->captured = target;
    app->down_x = x;
    app->down_offset = app->offset;
    app->gesture = 0;
    if (floor_controls(app) && !pane_layer(target) && hit(app,local_x,y)==ELEM_TIMELINE) {
      target->scrubbing=target->seek_pending=1;
      target->seek_x=local_x;
      target->lv.fling=target->down=target->tap.serial=0;
      app->dirty=1;
    } else pointer(app, event, local_x, y, mouse);
  } else if (app->captured && target->scrubbing) {
    /* The timeline owns both axes until release, even outside its pane.
     * Never classify its motion using a previous list press's y_down. */
    if (event==2) {
      app->captured=NULL;
      target->scrubbing=target->seek_pending=0;
      if (floor_controls(app)) floor_seek(app,local_x);
    } else {
      target->seek_x=local_x;
      target->seek_pending=1;
    }
    app->dirty=1;
  } else if (app->captured) {
    int dx = x - app->down_x, dy = y - target->y_down;
    if (!app->gesture && (abs(dx) > 5 || abs(dy) > 5))
      app->gesture = abs(dx) > abs(dy) ? 1 : -1;
    if (app->gesture) target->tap.serial=0;
    if (app->gesture == 1) {
      target->pressed = ELEM_NONE;
      if (document_pan(app,target->press,app->down_x-x)) app->down_x=x;
      else if (app->multi && !pane_layer(target)) pan_to(app, app->down_offset - dx);
      if (event == 2) cancel_pointer(app);
      app->dirty = 1;
    } else if (event == 2) {
      /* A short flick may have no intermediate SDL motion event. */
      if (!mouse && app->gesture<0 && target->y_last!=y) pointer(app,1,local_x,y,mouse);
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
  if (app_layer(app)) {
    if (app_layer(app)==PRESENT_SYNC && !app->overlay.moving && vertical) sheet_scroll(app,-vertical*44);
    return;
  }
  Pane *target=pane_at(app,x);
  if (target) {
    target->tap.serial=0;
    app->pane=target;
    int local=x-pane_x(app,depth_of(app,target));
    if (pane_layer(target)==PRESENT_PHOTO && !target->review_image) {
      if (!target->presentation.moving && vertical) {
        photo_transform(&target->zoom,local,app->mouse_y,0,0,pow(1.25,vertical));
        app->dirty=1;
      }
      app->pane=&app->panes[app->leaf];
      return;
    }
    if (horizontal && document_pan(app,document_target(app,local,app->mouse_y,0),-horizontal*48))
      horizontal=0;
    app->pane=&app->panes[app->leaf];
  }
  if (target && pane_layer(target)) {
    app->pane=target;
    if (!target->presentation.moving && vertical) sheet_scroll(app,-vertical*44);
    app->pane=&app->panes[app->leaf];
    return;
  }
  if (horizontal && app->multi) {
    clear_hover(app);
    pan_to(app, app->offset - horizontal * 48);
  }
  if (!vertical) return;
  target=pane_at(app,x);
  if (!target || target->screen==HOME) return;
  app->pane=target;
  RowCtx rc = { .app = app };
  RFListModel model = make_model(&rc);
  target->bunk.agenda.moving=0;
  rf_list_scroll_to(&target->lv, &model, list_height(app), target->lv.pos - (double)vertical * 48);
  target->lv.continuous=1;
  /* Wheel and trackpad events have no press/release. Each pulse restarts
   * the same indicator that fades after a touch scroll. */
  rf_list_bar_tick(&target->lv, 1, SDL_GetTicks());
  app->dirty = 1;
  app->pane = &app->panes[app->leaf];
}

static void layout_surface(App *app, int w, int h, int top)
{
  if (w <= 0 || h <= top) return;
  /* Scale down only when the window is smaller than the basic controls. */
  int shorter = w < h ? w : h;
  double scale = shorter < 320 ? 320.0 / shorter : 1.0;
  int width = (int)(w * scale + 0.5), full = (int)(h * scale + 0.5);
  top = (int)(top * scale + 0.5);
  if (app->keyboard.owner && (width!=app->viewport_w || full!=app->viewport_h || top!=app->viewport_top)) {
    /* A rotation invalidates the old keyboard's coordinate system. */
    app->keyboard_fraction=app->keyboard.to;
    app->editor_fraction=app->keyboard.to_editor;
    app->keyboard.owner=NULL;
  }
  int height = full - top - (int)(full * app->keyboard_fraction + 0.5);
  int multi = w >= 2 * MIN_PANE;
  /* A temporary window size during suspension can leave SDL inset even
   * when the final layout is unchanged. Refit the whole drawable first. */
  (void)SDL_RenderSetViewport(app->renderer, NULL);
  (void)SDL_RenderSetLogicalSize(app->renderer, width, full);
  if (top) {
    SDL_Rect content = {0, top, width, full - top};
    (void)SDL_RenderSetViewport(app->renderer, &content);
  }
  if (width == app->viewport_w && full == app->viewport_h && top == app->viewport_top &&
      height == app->height && multi == app->multi) return;
  app->viewport_top = top;
  cancel_pointer(app);
  clear_hover(app);
  int old_height = app->height;
  app->multi = multi;
  app->viewport_w = width;
  app->viewport_h = full;
  /* Pick the same width for the entire path, so adding detail doesn't
   * push the factory offscreen when three usable columns fit. */
  int columns = !multi ? 1 : width >= 3 * MIN_PANE ? 3 : 2;
  app->width = (width - (columns-1)*PANE_DIVIDER) / columns;
  if (multi && app->width > MAX_PANE) app->width = MAX_PANE;
  cancel_navigation_motion(app);
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    app->pane = &app->panes[i];
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    app->height = old_height;
    int at_bottom = app->pane->screen == DETAIL && !app->pane->newest &&
      app->pane->lv.pos >= rf_list_max(&app->pane->lv, &model, list_height(app)) - 2;
    app->height = height;
    if (app->pane->workspace==MAIL_READ) mail_reflow(app->pane,app->width);
    if (app->pane->picker_view) picker_refresh(app);
    if (!multi && i!=app->leaf && app->pane->list_menu) app->pane->list_menu=0;
    if (old_height != height || app->pane->workspace==MAIL_READ)
      rf_list_scroll_to(&app->pane->lv, &model, list_height(app), at_bottom ? INT_MAX : app->pane->lv.pos);
  }
  app->pane = &app->panes[app->leaf];
  reveal_leaf(app);
  if (app->text_pane) {
    if (!multi && app->text_pane != app->pane) stop_text(app);
#ifndef RF_PLATFORM_EDITOR
    else {
      app->pane = app->text_pane;
      place_text_input(app,has_composer(app->pane) ? composer_box(app) : search_box(app));
      app->pane = &app->panes[app->leaf];
    }
#endif
  }
  app->dirty = 1;
}

static void layout(App *app, SDL_Window *window)
{
  int w = 0, h = 0, top = 0;
  SDL_GetWindowSize(window, &w, &h);
#ifdef __IPHONEOS__
  top = rf_ios_view_points(window, &w, &h);
#endif
  layout_surface(app, w, h, top);
}

static void first_home(App *app)
{
  wake_factory(app);
  app->pane->tick_last=SDL_GetTicks();
  app->dirty=1;
}

#ifdef RF_NOC_CLIENT
#include "startup_cache.h"
#endif

static int input(App *app, SDL_Window *window, const SDL_Event *event)
{
#ifdef RF_NOC_CLIENT
  if (app->cache_boot!=CACHE_READY && cache_boot_input(app,event)) return 1;
#endif
  if (event->type==SDL_KEYDOWN || event->type==SDL_TEXTINPUT || event->type==SDL_TEXTEDITING) {
    Pane *leaf=&app->panes[app->leaf];
#ifdef RF_HELM_MEDIA
    if (app->player.open) {
      if (!app->overlay.moving && event->type==SDL_KEYDOWN && !event->key.repeat)
        player_key(app,event->key.keysym.sym);
      return 1;
    }
#endif
    Pane *list=list_owner(app);
    Pane *owner=!app_layer(app) && (list->list_menu || list->goal_open || list->confirm_read_all) ? list : leaf;
    if (owner->goal_open && !app_layer(app) && !owner->list_menu) {
      app->pane=owner;
      if (event->type==SDL_KEYDOWN) {
        SDL_Keycode key=event->key.keysym.sym;
        if (key==SDLK_ESCAPE) {
          if (!event->key.repeat && !owner->composing) activate_control(app,ELEM_GOAL_CANCEL);
          app->pane=leaf; return 1;
        }
        if (!app->text_pane && key!=SDLK_TAB) {
          if (key==SDLK_DOWN || key==SDLK_UP) goal_move(app,key==SDLK_DOWN ? 1 : -1);
          else if (key==SDLK_a) activate_control(app,ELEM_ROOT);
          else if (key==SDLK_RETURN || key==SDLK_KP_ENTER) {
            GoalLayout g=goal_layout(app);
            if (event->key.keysym.mod & (KMOD_CTRL|KMOD_GUI)) activate_control(app,ELEM_QUEUE);
            else if (owner->goal_focus>=0 && owner->goal_focus<g.rows)
              activate_control(app,goal_row_id(&g,owner->goal_focus));
          }
          app->pane=leaf; return 1;
        }
      }
    } else if (app_layer(app) || pane_layer(owner)) {
      app->pane=owner;
      if (event->type==SDL_KEYDOWN && !(event->key.repeat && event->key.keysym.sym==SDLK_ESCAPE))
        layer_key(app,event->key.keysym.sym);
      app->pane=leaf;
      return 1;
    }
  }
  if (app->text_pane && (event->type == SDL_TEXTINPUT || event->type == SDL_TEXTEDITING ||
      (event->type == SDL_KEYDOWN && event->key.keysym.sym != SDLK_ESCAPE)))
    app->pane = app->text_pane;
  /* The first registered loader wake can also be SDL_USEREVENT. Only
   * the editor addresses its relayout request to this application. */
  if (event->type==SDL_USEREVENT && event->user.data1==app) {
    layout(app,window);
    return 1;
  }
#ifdef RF_NOC_CLIENT
  if (app->loader && event->type==app->loader->wake) { app->dirty=1; return 1; }
#endif
  switch (event->type) {
    case SDL_APP_TERMINATING:
    case SDL_QUIT: return 0;
    case SDL_APP_LOWMEMORY:
      release_textures(app);
      if (!app->background && app->pane->photo_draft.key) photo_draft_refresh(app);
      break;
    case SDL_APP_WILLENTERBACKGROUND:
      app->background = 1;
#ifdef RF_HELM_MEDIA
      media_foreground(app,0);
#endif
      draft_flush(app);
      release_textures(app);
      break;
    case SDL_APP_DIDENTERFOREGROUND:
      app->background = 0;
      if (app->pane->photo_draft.key) photo_draft_refresh(app);
#ifdef RF_NOC_CLIENT
      app->photo_check = 1;
#endif
#ifdef RF_HELM_MEDIA
      media_foreground(app,1);
#ifdef __IPHONEOS__
      /* A pending dismissal can finish while hidden. Reconcile before
       * measuring the viewport or processing the next input event. */
      rf_ios_window_player(window, app->player.open);
#endif
#endif
      layout(app, window);
      app->dirty = 1;
      break;
    case SDL_WINDOWEVENT:
      if (event->window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
          event->window.event == SDL_WINDOWEVENT_RESTORED) {
        layout(app, window);
        app->dirty = 1;
      }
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
      if (photo_touch(app,&event->tfinger)) break;
      if (!app->finger_active) {
        app->finger = event->tfinger.fingerId;
        app->finger_active = 1;
        app->touch_time=event->tfinger.timestamp;
        /* SDL already normalizes touches to the renderer's viewport. */
        route_pointer(app, 0, (int)(event->tfinger.x * app->viewport_w),
                      (int)(event->tfinger.y * (app->viewport_h - app->viewport_top)), 0);
      }
      break;
    case SDL_FINGERMOTION:
    case SDL_FINGERUP:
      if (photo_touch(app,&event->tfinger)) break;
      if (app->finger_active && event->tfinger.fingerId == app->finger) {
        app->touch_time=event->tfinger.timestamp;
        route_pointer(app, event->type == SDL_FINGERUP ? 2 : 1,
                      (int)(event->tfinger.x * app->viewport_w),
                      (int)(event->tfinger.y * (app->viewport_h - app->viewport_top)), 0);
        if (event->type == SDL_FINGERUP) { app->finger_active = 0; app->touch_time=0; }
      }
      break;
    case SDL_MOUSEWHEEL:
#ifdef __EMSCRIPTEN__
      app->mouse_x=event->wheel.mouseX;
      app->mouse_y=event->wheel.mouseY;
#else
      if (app->multi && (SDL_GetModState() & KMOD_SHIFT)) {
        wheel_at(app, app->mouse_x, event->wheel.x ? event->wheel.x : event->wheel.y, 0);
        break;
      }
#endif
      wheel_at(app, app->mouse_x, event->wheel.x, event->wheel.y);
      break;
#ifndef RF_PLATFORM_EDITOR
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
      if (app->pane->writing) host_append(app, event->text.text);
      break;
    case SDL_TEXTEDITING:
      if (app->pane->writing) {
        app->pane->composing = !!event->edit.text[0];
        app->dirty = 1;
      }
      break;
#endif
    case SDL_KEYDOWN:
      if (app->pane->writing && app->pane->composing) {
        /* Let the IME handle navigation, confirmation and cancellation. */
        break;
      } else if (event->key.keysym.sym == SDLK_ESCAPE && app->pane->screen != HOME) {
        if (app->multi) {
          SDL_Rect close = header_icon(app,0);
          click(app,close.x+22,close.y+22);
        } else click(app, 30, 27);
      } else if (app->pane->workspace==MAIL_READ && !app->text_pane &&
                 (event->key.keysym.sym==SDLK_PAGEUP || event->key.keysym.sym==SDLK_PAGEDOWN)) {
        RowCtx rc={ .app=app };
        RFListModel model=make_model(&rc);
        int page=(int)fmax(MAIL_LINE_HEIGHT,list_height(app)-MAIL_LINE_HEIGHT);
        rf_list_scroll_to(&app->pane->lv,&model,list_height(app),app->pane->lv.pos+
                          (event->key.keysym.sym==SDLK_PAGEUP ? -page : page));
        app->dirty=1;
      } else if (sessions_mode(app) && !app->pane->search_on && !app->text_pane && !event->key.repeat &&
                 !(event->key.keysym.mod & (KMOD_CTRL | KMOD_GUI | KMOD_ALT)) && event->key.keysym.sym==SDLK_a) {
        activate_control(app,ELEM_NEW_GOAL);
      } else if (tools_visible(app) && !app->text_pane && !event->key.repeat &&
                 !(event->key.keysym.mod & (KMOD_CTRL | KMOD_GUI | KMOD_ALT)) &&
                 (event->key.keysym.sym == SDLK_s || event->key.keysym.sym == SDLK_o ||
                  event->key.keysym.sym == SDLK_t)) {
        int command = event->key.keysym.sym == SDLK_t ? ELEM_TIER :
                      event->key.keysym.sym == SDLK_o ? ELEM_ORDER : ELEM_TOOL0 + 3;
        SDL_Rect frame;
        if ((command == ELEM_ORDER && !app->pane->request_only) || box_for(app, command, &frame)) activate_control(app, command);
      }
      else if (app->multi && !app->text_pane &&
               (event->key.keysym.sym == SDLK_LEFT || event->key.keysym.sym == SDLK_RIGHT)) {
        clear_hover(app);
        pan_to(app, app->offset + (event->key.keysym.sym == SDLK_LEFT ? -1 : 1) * pane_stride(app));
      }
      else if (app->pane->screen == HOME && event->key.keysym.sym>=SDLK_1 &&
               event->key.keysym.sym<SDLK_1+room_count(app)) {
        SDL_Rect card = card_box(app, event->key.keysym.sym-SDLK_1);
        click(app, card.x + 1, card.y + 1);
      }
      else if (mess_actions(app) && !app->text_pane && event->key.keysym.sym==SDLK_TAB &&
               (app->pane->photo_draft.key || app->pane->artwork[0] || app->pane->composer_focus ||
                (event->key.keysym.mod & KMOD_SHIFT) || (app->networked && !app->pane->can_queue))) {
        const int ids[]={ELEM_MESS_READ,ELEM_COMPOSER,ELEM_REVIEW_IMAGE,ELEM_ATTACH,ELEM_REMOVE_IMAGE,ELEM_PICKER,ELEM_PICKERCLEAR,ELEM_QUEUE};
        int count=SDL_arraysize(ids),step=event->key.keysym.mod & KMOD_SHIFT ? -1 : 1;
        int i=0; SDL_Rect b;
        while (i<count && ids[i]!=app->pane->composer_focus) i++;
        if (i==count) i=step>0 ? -1 : 0;
        for (int k=0;k<count;k++) {
          i=(i+step+count)%count;
          if (box_for(app,ids[i],&b)) { app->pane->composer_focus=ids[i]; break; }
        }
        app->dirty=1;
      }
      else if (app->pane->composer_focus && !app->text_pane && !event->key.repeat &&
               (event->key.keysym.sym==SDLK_RETURN || event->key.keysym.sym==SDLK_SPACE)) {
        SDL_Rect b;
        if (box_for(app,app->pane->composer_focus,&b)) activate_control(app,app->pane->composer_focus);
      }
      else if (event->key.keysym.sym == SDLK_TAB && has_composer(app->pane) &&
               composer_allowed(app,app->pane) && !app->pane->writing) {
        SDL_Rect field = composer_box(app);
        click(app, field.x + 5, field.y + 5);
      }
      else if (event->key.keysym.sym == SDLK_RETURN && app->pane->screen == LIST &&
               app->text_pane != app->pane)
        click(app, 40, list_top(app) + 12);
#ifndef RF_PLATFORM_EDITOR
      else if (event->key.keysym.sym == SDLK_BACKSPACE && app->text_pane == app->pane) {
        Pane *p = app->pane;
        char *text = sessions_mode(app) && p->search_on ? p->search : NULL;
        if (p->writing) text = p->draft;
        size_t n = text ? strlen(text) : 0;
        if (n && !p->composing) {
          while (--n > 0 && ((unsigned char)text[n] & 0xc0) == 0x80) {}
          text[n] = '\0';
          if (text == p->search) sessions_rebuild(app);
          else draft_flush(app);
          app->dirty = 1;
        }
      }
      else if (event->key.keysym.sym == SDLK_RETURN && app->pane->writing &&
               !(event->key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) {
        host_append(app, "\n");
      }
      else if (event->key.keysym.sym == SDLK_RETURN && !app->pane->photo_draft.key && compose_ready(app) &&
               (event->key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) {
        /* Queue via the same path as the button. */
        SDL_Rect queue = queue_box(app);
        click(app, queue.x + queue.w / 2, queue.y + queue.h / 2);
      }
#endif
      break;
    default: break;
  }
  app->pane = &app->panes[app->leaf];
  return 1;
}

static void advance_effects(App *app, Uint32 now)
{
  if (app->keyboard.owner) {
    double phase=-1.;
#ifdef __IPHONEOS__
    phase=rf_ios_keyboard_phase();
#endif
    keyboard_tick(app,now,phase);
#ifdef RF_TRACE_FRAMES
    boot("keyboard: elapsed=%u/%u native=%.3f phase=%.3f height=%d\n",
         (unsigned)(now-app->keyboard.started),(unsigned)app->keyboard.duration,
         phase,app->keyboard.phase,app->height);
#endif
  }
  if (app->factory_moving) {
    if (app->background || (!app->multi && app->leaf != HOME && !app->slide) ||
        now - app->factory_start >= RF_FACTORY_ACTIVE_MS) app->factory_moving = 0;
    /* Retain the requested phase as a cold-atlas fallback under overlays.
     * Dismissal does not extend the activity window or replay missed phases. */
    else if (!app_layer(app) && app->factory_phase != rf_motion_factory_phase(now)) {
      app->factory_phase = rf_motion_factory_phase(now);
      app->dirty = 1;
    }
  }
  if (app->entering) {
    /* Start at the first frame after synchronous destination preparation,
     * not before the contacts/calendar query on a slower device. */
    if (app->slide_pending) {
      app->enter_started=now;
      app->slide_pending=0;
    }
    unsigned elapsed = now - app->enter_started;
    if (app->dir > 0) advance_push(app,elapsed);
    else {
      unsigned limit = app->multi ? RF_STRIP_PHASES : rf_motion_slide_phases(app->room_transition);
      unsigned age = rf_motion_phase(elapsed,limit);
      if (app->multi) {
        double left = 1. - rf_motion_strip((double)age / limit);
        app->strip_shift = (int)round(left*app->strip_from);
      } else if (app->slide) app->slide = (int)(limit - age);
      app->entering = age < limit;
      if (!app->entering) ghost_clear(&app->ghost);
      app->dirty = 1;
    }
  }
  if (app->fade) {
    int fade = RF_THEME_PHASES - (int)rf_motion_phase(now - app->fade_started, RF_THEME_PHASES);
    if (app->fade != fade) app->dirty = 1;
    app->fade = fade;
  }
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    Pane *pane = &app->panes[i];
    if (pane->motion.active) {
      chat_motion_tick(&pane->motion,now,keyboard_send_phase(app,pane));
      app->dirty=1;
    }
    if (pane->pop_id != ELEM_NONE) {
      int age = (int)rf_motion_phase(now - pane->pop_started, RF_RING_PHASES);
      if (pane->pop_age != age) app->dirty = 1;
      pane->pop_age = age;
      if (age == RF_RING_PHASES) pane->pop_id = ELEM_NONE;
    }
    if (pane->toast_until && SDL_TICKS_PASSED(now,pane->toast_until)) {
      pane->toast_until=0;
      app->dirty=1;
    }
    app->pane=pane;
#ifdef RF_NOC_CLIENT
    if (pane->stats_loading==STATS_QUEUED && (i==app->leaf || app->multi) && !rf_noc_worker_busy(app->noc))
      pane->stats_loading=rf_noc_worker_action(app->noc,"statistics",pane->stats_key,NULL);
    if (pane->projection_queued && !rf_noc_worker_busy(app->noc)) {
      char body[16];
      snprintf(body,sizeof body,"%d:%d",pane->tier_pending,pane->pending_errors);
      if (rf_noc_worker_action(app->noc,"present",pane->thread,body)) pane->projection_queued=0;
    }
#endif
    if (pane->seek_pending && floor_controls(app)) {
      pane->seek_pending=0;
      if (pane->scrubbing && !pane_layer(pane)) floor_seek(app,pane->seek_x);
    }
    if (mess_actions(app)) composer_tick(app,now);
    else if (pane->composer.moving || pane->composer.phase) memset(&pane->composer,0,sizeof pane->composer);
    /* A delayed tap can open the reader. Start its transition in this
     * frame, before native idle waits for another input event. */
#ifdef RF_NOC_CLIENT
    if (bunk_agenda(&pane->bunk)) bunk_agenda_tick(app,pane,now);
#endif
    if (i>=LIST) document_tick(app,now);
    tick_presentation(app,&pane->presentation,pane_layer(pane),now);
    surface_tick(app,&pane->presentation,now);
  }
  app->pane=&app->panes[app->leaf];
  tick_presentation(app,&app->overlay,app_layer(app),now);
  surface_tick(app,&app->overlay,now);
#ifdef RF_HELM_MEDIA
  if (player_fading(app)) player_advance_fade(app,now);
#endif
  Pane *editor=app->resume_editor;
  if (editor && !app_layer(app) && !pane_layer(editor) && !pane_layer(app->pane) && !list_owner(app)->list_menu) {
    app->resume_editor=NULL;
    if (!app->text_pane && !editor->artwork[0] && (editor==app->pane || app->multi)) {
      app->pane=editor;
      if (floor_list(editor) && editor->search_on) start_text(app,search_box(app));
      else if (composer_allowed(app,editor) || editor->mail.draft) {
        editor->writing=1;
        start_text(app,composer_box(app));
      }
      app->pane=&app->panes[app->leaf];
    }
  }
}

static int list_dragging(const Pane *pane)
{
  return pane->down && pane->dragged && !pane_layer(pane);
}

static int animating(const App *app)
{
#ifdef RF_HELM_MEDIA
  if (player_fading(app)) return 1;
#endif
  if (app->keyboard.owner || app->entering || app->fade || app->overlay.moving || app->overlay.touch.view.fling ||
      (app->factory_moving && !app_layer(app))) return 1;
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    const Pane *pane = &app->panes[i];
    if (pane->motion.active || pane->composer.moving || pane->bunk.agenda.moving || pane->bunk.agenda.marking ||
        pane->presentation.moving || pane->presentation.touch.view.fling || pane->pop_id != ELEM_NONE || pane->lv.fling ||
        (pane->screen != HOME && pane->lv.bar && !list_dragging(pane))) return 1;
  }
  return 0;
}

static int native_frame_wait(const App *app, Uint32 origin, Uint32 now, int present_vsync)
{
  if (app->background) return -1;
#ifdef RF_NOC_CLIENT
  if (app->cache_boot!=CACHE_READY) {
    if (app->dirty) return 0;
    if (app->cache_boot==CACHE_WAIT)
      return SDL_TICKS_PASSED(now,app->cache_due) ? 0 : (int)(app->cache_due-now);
    return -1;
  }
#endif
  if (!app->dirty && !animating(app)) return -1;
  if (present_vsync) return 0;
  Uint32 sample = app->motion_sampled;
  if (app->entering) {
    origin = app->enter_started;
    /* A delayed tap can start navigation while effects are being updated. */
    if (!SDL_TICKS_PASSED(sample, origin)) sample = origin;
  }
  /* Wake for the first phase not sampled yet, on the same grid as the
   * slide. Round the absolute phase boundary up, not each frame period. */
  Uint32 offset = (sample - origin) % 1000;
  Uint32 phase = offset * RF_MOTION_HZ / 1000 + 1;
  Uint32 next = (phase * 1000 + RF_MOTION_HZ - 1) / RF_MOTION_HZ - offset;
  Uint32 spent = now - sample;
  return spent < next ? (int)(next - spent) : 0;
}

/* Wake for the first tick that can dispatch a pending single activation:
 * strictly past the double-tap window, never earlier and never up to a
 * coarse 32 ms poll later. A tap held past its deadline — finger down or a
 * preview awaiting repaint — keeps that coarse poll instead of spinning.
 * Returns the smallest such wait, or -1 when no pane holds a tap. */
static int document_wait_ms(const App *app, Uint32 now)
{
  int wait = -1;
  for (int i = HOME; i <= (int)app->leaf; ++i) {
    const RFDocTap *tap = &app->panes[i].tap;
    if (!tap->serial) continue;
    Uint32 due = tap->when + DOCUMENT_DOUBLE_MS + 1;
    int until = SDL_TICKS_PASSED(now, due) ? 32 : (int)(due - now);
    if (wait < 0 || until < wait) wait = until;
  }
  return wait;
}

#if defined(RF_SYSTEM_TEST) || defined(RF_REC_BENCHMARK)
/* Installed only on the UI connection. Do not collect SQL or bound values. */
static unsigned ui_sql;
#ifdef RF_SYSTEM_TEST
static unsigned prepared_sql;
static double frame_started;
#endif
static int count_statement(unsigned kind,void *ctx,void *statement,void *text)
{
  (void)kind; (void)ctx; (void)statement; (void)text;
  ++ui_sql;
  return 0;
}
#endif

/* Returns -1 on close, 0 if clean/hidden, or 1 if the caller should render. */
static int advance(App *app, int snapshot_chat)
{
#ifdef RF_SYSTEM_TEST
  frame_started=emscripten_get_now();
  ui_sql=0;
#endif
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (!input(app, app->window, &event)) return -1;
  }
#ifdef RF_NOC_CLIENT
  if (app->cache_boot!=CACHE_READY) {
    if (!app->background && app->cache_boot==CACHE_WAIT && SDL_TICKS_PASSED(SDL_GetTicks(),app->cache_due))
      cache_boot_upgrade(app);
    if (app->cache_boot!=CACHE_READY) return !app->background && app->dirty;
  }
  /* Keep the published revision pending through pointer release, momentum
   * and the indicator fade (including wheel bursts). The final fade tick
   * must also process deferred updates before the native loop sleeps. */
  int scrolling=lists_moving(app);
  if (app->networked && !scrolling) {
    RFSyncStatus old=app->sync;
    app->sync=rf_noc_status(app->noc);
#ifdef RF_HELM_MEDIA
    if (old.rec.state!=RF_CURRENT && app->sync.rec.state==RF_CURRENT) podcast_retry_artwork(app);
#endif
    if (app->leaf>=LIST && app->panes[LIST].module==RF_REC) {
      if (old.rec_revision!=app->sync.rec_revision ||
          (app->pane->workspace==REC_READER && old.rec_body_revision!=app->sync.rec_body_revision)) app->dirty=1;
      if (old.rec.state!=app->sync.rec.state || old.rec_absent!=app->sync.rec_absent ||
          old.failed!=app->sync.failed || old.unknown!=app->sync.unknown || old.queued!=app->sync.queued)
        rec_invalidate(app);
    }
    int level=sync_health(app).level;
    if (level!=app->sync_level || (app->sync_open && SDL_GetTicks()-app->sync_tick>=1000u)) {
      app->sync_tick=SDL_GetTicks();
      app->dirty=1;
    }
    app->sync_level=level;
  }
  RFNocReport *report = &app->outcome_report;
  if (app->networked &&
      rf_noc_worker_outcome(app->noc, app->outcome_buf, sizeof app->outcome_buf, report)) {
    if (report->mail_job) {
      mail_finished(app,report->mail_job);
      free(report->mail_job->original);
      free(report->mail_job->data);
      free(report->mail_job);
      report->mail_job=NULL;
    } else if (!strncmp(app->outcome_buf,"MAIL ",5)) {
      mail_complete(app,!strcmp(app->outcome_buf,"MAIL READY"));
    } else if (!strcmp(app->outcome_buf,"FLOOR RESPONSES")) {
      Pane *p=app->pane;
      if (p->panel.section==FLOOR_RESPONSES && p->panel.pending && !strcmp(report->session,p->thread)) {
        p->panel.pending=0;
        p->panel.failed=!report->count;
        if (report->count) floor_reload(app);
      }
    } else if (report->session[0]) {
      Pane *p = app->pane;
      if (!strncmp(app->outcome_buf,"READ ",5)) {
        if (p->module == RF_MESS && !strcmp(report->session,p->thread))
          p->notice = !strcmp(app->outcome_buf,"READ CONFIRMED") ? NULL : "Read not confirmed — check before retrying";
      } else if (!strncmp(app->outcome_buf,"STATISTICS ",11)) {
        if (app->leaf>CHAT_DEPTH && app->panes[CHAT_DEPTH+1].floor_destination==LINK_STATS)
          p=&app->panes[CHAT_DEPTH+1];
        if (p->stats_open && p->stats_loading==1 && !strcmp(report->session,p->stats_key)) {
          if (p->floor_destination==LINK_STATS) p->chat_version=rf_store_floor_version(&app->store);
          p->stats_loading=0;
          p->stats_ready=!!report->count;
          rf_statistics_clear(&p->stats);
          p->stats=report->stats;
          report->stats=(RFStatistics){0};
          p->stats_scope=p->stats.combined;
          if (p->stats_ready && p->session_managed && !p->stats.combined)
            p->stats_ready=stats_single_lead(p);
          stats_sort(p);
          stats_restore_anchor(p,app->height);
        }
        rf_statistics_clear(&report->stats);
      } else {
        for (int i=WORKSPACE_DEPTH;i<=app->leaf;++i) {
          Pane *target=&app->panes[i];
          if (!target->session_detail || target->projection_queued || strcmp(report->session,target->thread)) continue;
          target->tier_pending=0;
          target->notice=!strcmp(app->outcome_buf,"TIER UPDATED") ? NULL : "View change failed — previous view kept";
          if (target->notice) target->activity_line=0;
        }
      }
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
  Pane *picker=app->pane;
  if (picker->picker_read_pending && picker->picker_view && !rf_noc_worker_busy(app->noc)) {
    picker_fetch(app,"packs",picker->thread,NULL);
    app->dirty=1;
  }
  if (app->networked && !scrolling) mail_updates(app);
  unsigned revision = rf_noc_worker_revision(app->noc);
  unsigned photo_revision = rf_noc_worker_photo_revision(app->noc);
  if (app->photo_check || photo_revision != app->photo_revision) {
    app->photo_check = 0;
    app->photo_revision = photo_revision;
    photo_refresh(app);
  }
  int projection_changed = revision != app->noc_revision;
  if (!scrolling && projection_changed) {
    app->noc_revision = revision;
    app->dirty = 1;
    for (int i=LIST; i<=app->leaf; ++i) {
      app->pane = &app->panes[i];
      if (app->pane->screen==LIST && (app->pane->workspace==CHAT_LIST || app->pane->workspace==FLOOR_MENU)) refresh_list(app);
      if (app->pane->floor_destination==LINK_STATS) {
        Pane *stats=app->pane;
        RFFloorAccess access=rf_floor_access(&app->store,stats->thread);
        if (access.removed || !access.root) {
          stats->access.removed=1;
          stats->stats_menu=stats->stats_ready=stats->stats_loading=0;
          rf_statistics_clear(&stats->stats);
        }
      }
      if (app->pane->workspace==MESS_MENU) rf_store_chat_counts(&app->store,&app->pane->mail.chats);
    }
    app->pane = &app->panes[app->leaf];
    if (app->pane->request_only && !app->captured && !pane_layer(app->pane)) navigation_promote_job(app);
    if (app->pane->panel.section && !app->captured && !app->pane->panel.pending) floor_reload(app);
    /* A global worker wake does not imply a changed FLOOR projection. */
    Pane *p=app->pane;
    if (p->screen==DETAIL && (!floor_chat(p) ||
        !rf_store_same_version(p->chat_version,rf_store_floor_version(&app->store))))
      refresh_visible_detail(app);
  }
  unsigned pack_revision = rf_noc_worker_pack_revision(app->noc);
  if (!scrolling && (projection_changed || pack_revision != app->pack_revision)) {
    app->pack_revision = pack_revision;
    if (app->pane->picker_view) {
      picker_refresh(app);
      app->dirty = 1;
    }
  }
#ifdef RF_HELM_MEDIA
  media_update(app);
  podcast_publish_load(app);
#endif
  if (!scrolling) rec_poll_ui(app);
  if (app->networked) navigation_tick(app);
  if (!app->background) reap_media(app);
#endif
  if (snapshot_chat && app->pane->screen == LIST && app->pane->count > 0)
    click(app, 40, list_top(app) + 20);
  Uint32 now = SDL_GetTicks();
  app->motion_sampled = now;
  advance_effects(app, now);
  for (int i = LIST; i <= (int)app->leaf; ++i) {
    app->pane = &app->panes[i];
    Pane *pane = app->pane;
    double dt = pane->lv.fling ? (now - pane->tick_last) / 1000.0 : 0;
    pane->tick_last = now;
    if (dt > RF_SCROLL_MAX_DT) dt = RF_SCROLL_MAX_DT;
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    if (rf_list_physics(&pane->lv, &model, list_height(app), dt)) app->dirty = 1;
    if (rf_list_bar_tick(&pane->lv, list_dragging(pane) || pane->lv.fling, now)) {
      app->dirty = 1;
#ifdef RF_NOC_CLIENT
      if (!pane->lv.bar && scrolling && app->loader) {
        SDL_Event wake={.type=app->loader->wake};
        SDL_PushEvent(&wake);
      }
#endif
    }
  }
  int prepared_bunk=0;
#ifdef RF_NOC_CLIENT
  if (app->leaf>=WORKSPACE_DEPTH && app->panes[LIST].module==RF_BUNK) {
    bunk_frame(app);
    prepared_bunk=1;
  }
#endif
  if (app->dirty && !app->background) {
#if defined(__IPHONEOS__) && defined(RF_HELM_MEDIA)
    /* Dismissal keeps the layer open until the animation actually ends. */
    if (rf_ios_window_player(app->window, app->player.open)) layout(app, app->window);
#endif
    /* Reading anchors preserve scroll position only. Receipts require Read. */
    for (int i = (int)app->leaf; !prepared_bunk && i >= LIST; --i) {
      if (i != (int)app->leaf && !app->multi) continue;
      int x = pane_x(app, i);
      if (x + app->width <= 0 || x >= app->viewport_w) continue;
      app->pane = &app->panes[i];
      prepare_rows(app);
      if (!app->slide && !app->panel_gap && !app->strip_shift) remember_reading(app);
    }
    app->pane = &app->panes[app->leaf];
#ifdef RF_HELM_MEDIA
    media_place_surface(app);
#endif
    return 1;
  }
  app->pane = &app->panes[app->leaf];
  return 0;
}

static int save_frame(App *app, const char *path);

#ifdef RF_REC_BENCHMARK
#include "../tests/rec_benchmark.h"
#endif

#ifdef RF_BENCHMARK
/* One deterministic journey through the seeded 12,000-row conversation. */
static void benchmark_step(App *app, Uint32 now)
{
  RFBench *b = &app->bench;
  if (app->networked || b->step >= RF_BENCH_STEPS || !SDL_TICKS_PASSED(now, b->due)) return;
  /* Home animates for 4.5 seconds, not a fixed number of presents. Start
   * the idle probe only after that intentional animation has finished. */
  if (!b->step && app->factory_moving) { b->due=now+16; return; }
  unsigned step = b->step++;
  b->due = now + 16;
  Uint64 input_at = SDL_GetPerformanceCounter();
  int input_event = 1;
  if (step == 70) click(app, 80, 235);
  else if (step == 94) click(app, 80, list_top(app) + 20);
  else if (step == 108) click(app, 80, list_top(app) + 20);
  else if (step == 145) {
    RowCtx rc = { .app = app };
    RFListModel model = make_model(&rc);
    rf_list_scroll_to(&app->pane->lv, &model, area_height(app), rf_list_max(&app->pane->lv, &model, area_height(app)) / 2);
    app->dirty = 1;
  } else if (step >= 153 && step < 153 + 4 * 12) {
    /* Four complete swipes. A fifth down/up without motion opens a reader. */
    unsigned pos = (step - 153) % 12;
    pointer(app, pos == 0 ? 0 : pos == 11 ? 2 : 1, 180, 140 + (int)pos * 28, 0);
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
#ifdef RF_NOC_CLIENT
  if (app->cache_boot!=CACHE_READY) {
    cache_boot_draw(app);
    return 0;
  }
#endif
  int retry=floor_frame_authority(app);
#ifdef RF_SYSTEM_TEST
  prepared_sql=ui_sql;
#endif
#ifdef RF_REC_BENCHMARK
  Uint64 drawing = SDL_GetPerformanceCounter();
#endif
  draw(app);
  if (retry) app->dirty=1;
  if (snapshot && !app->dirty && !animating(app))
    return save_frame(app, snapshot) < 0 ? -1 : 1;
#if defined(RF_BENCHMARK) || defined(RF_REC_BENCHMARK)
  Uint64 ready = SDL_GetPerformanceCounter();
#endif
  SDL_RenderPresent(app->renderer);
#ifdef RF_REC_BENCHMARK
  bench_present(app, drawing, ready);
#endif
#ifdef RF_SYSTEM_TEST
  rf_observe_metrics(prepared_sql,ui_sql-prepared_sql,app->ui.misses,emscripten_get_now()-frame_started);
  rf_observe_present(app->slide || app->entering || app->dirty || app->overlay.moving ||
                     app->pane->bunk.agenda.moving || app->pane->bunk.agenda.marking ||
                     list_owner(app)->presentation.moving || app->pane->presentation.moving);
#endif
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

#ifdef RF_PLATFORM_EDITOR
static int editor_visible(App *app)
{
  Pane *p = app->text_pane;
  if (!app_layer(app) && p && p->search_on && pane_layer(p)==PRESENT_AGENTS) return 1;
  if (app_layer(app) || (p && pane_layer(p) && pane_layer(p)!=PRESENT_GOAL)) return 0;
  if (p && floor_list(p) && p->search_on) return 1;
  return p && (composer_allowed(app,p) || (mail_writable(app,p) && p->mail.draft && !p->mail.pending && !p->mail.token[0])) &&
    p->writing && !p->view_root[0] && !p->artwork[0];
}

static const char *editor_value(const Pane *p)
{ return p->search_on ? p->search : p->draft; }

/* Platform editors own selection and undo. Commit only settled IME text;
 * search is local to the list and must never enter the durable draft. */
static int editor_input(App *app, const char *text, size_t length, int preedit)
{
  if (!app || !editor_visible(app)) return 0;
  Pane *p = app->text_pane;
  app->dirty = 1;
  p->composing = preedit;
  if (preedit) return 1;
  if (p->search_on) {
    if (!text || length >= sizeof p->search || memchr(text, 0, length) ||
        memchr(text, '\n', length) || memchr(text, '\r', length)) return 0;
    if (length == strlen(p->search) && !memcmp(p->search, text, length)) return 1;
    memcpy(p->search, text, length);
    p->search[length] = 0;
    Pane *active = app->pane;
    app->pane = p;
    sessions_rebuild(app);
    rf_list_reset(&p->lv);
    app->pane = active;
    return 1;
  }
  static const char full[] = "Draft full";
  if (!text || length > (size_t)draft_limit(p) || memchr(text, 0, length)) {
    p->notice = full;
    return 0;
  }
  if (p->notice == full) p->notice = NULL;
  if (length != strlen(p->draft) || memcmp(p->draft, text, length)) {
    draft_rebind(p,text,length);
    memcpy(p->draft, text, length);
    p->draft[length] = 0;
    Pane *active = app->pane;
    app->pane = p;
    draft_flush(app);
    app->pane = active;
  }
  return 1;
}

static SDL_Rect editor_frame(App *app)
{
  Pane *active = app->pane;
  app->pane = app->text_pane;
  SDL_Rect box = app->pane->search_on ? search_box(app) : composer_box(app);
  box.x += pane_x(app, depth_of(app,app->pane));
  app->pane = active;
  return box;
}
#endif

#ifdef __IPHONEOS__
/* UIKit callbacks run in SDL's main-thread run loop. Wake an idle wait
 * without recursively drawing or moving views inside a notification. */
static void ios_wake(App *app)
{
  SDL_Event event = {.type = SDL_USEREVENT};
  event.user.data1 = app;
  SDL_PushEvent(&event);
}

int rf_ios_edit(void *context, const char *text, size_t bytes, int marked)
{
  int ok = editor_input(context, text, bytes, marked);
  ios_wake(context);
  return ok;
}

int rf_ios_keyboard(void *context,double fraction,double editor,Uint32 duration)
{
  App *app=context;
  int moving=keyboard_target(app,fraction,editor,SDL_GetTicks(),duration);
  ios_wake(app);
  return moving;
}
#endif

#if defined(__EMSCRIPTEN__)
#include "../web/wheel.h"
static App *browser_app;

/* SDL normally drains its queue on the next frame. Dispatch the already
 * queued release/key within the trusted DOM gesture instead. */
EMSCRIPTEN_KEEPALIVE void rf_browser_gesture(void)
{
  App *app=browser_app;
  if (!app || !mess_actions(app) || !app->pane->photo_draft.allowed) return;
  SDL_Event e;
  while (SDL_PollEvent(&e)) if (!input(app,app->window,&e)) {
    (void)SDL_PushEvent(&e); break;
  }
}

EMSCRIPTEN_KEEPALIVE int rf_browser_format(const unsigned char *data,int n)
{ return n>0 ? rf_photo_format(data,n) : 0; }
#ifdef RF_HELM_MEDIA
static EM_BOOL browser_visibility(int type,const EmscriptenVisibilityChangeEvent *event,void *data)
{
  (void)type;
  App *app=data;
  if (!app->media_closing) {
    app->background=!!event->hidden;
#ifdef RF_NOC_CLIENT
    if (!event->hidden) app->photo_check=app->dirty=1;
#endif
    media_foreground(app,!event->hidden);
  }
  return EM_FALSE;
}
#endif
extern void rf_web_observe_viewport(void);
extern int rf_web_location(char *url,int capacity);
extern void rf_web_history(const char *url,int replace);
extern void rf_web_editor(const char *draft, int x, int y, int w, int h,
                          int viewport_w, int viewport_h, int color, int limit, int search);
static char browser_text[RF_GOAL_LIMIT+1];
EMSCRIPTEN_KEEPALIVE char *rf_browser_buffer(void) { return browser_text; }
EMSCRIPTEN_KEEPALIVE int rf_browser_input(int preedit, int length)
{
  return editor_input(browser_app, browser_text, (size_t)length, preedit);
}

EMSCRIPTEN_KEEPALIVE void rf_browser_submit(void)
{
  App *app = browser_app;
  if (!app || !editor_visible(app) || app->text_pane->search_on) return;
  Pane *active = app->pane;
  app->pane = app->text_pane;
  if (!app->pane->photo_draft.key && compose_ready(app)) activate_control(app, ELEM_QUEUE);
  app->pane = active;
}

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
#ifdef RF_HELM_MEDIA
  if (app->media_closing) {
    if (media_drain(app)) {
      browser_app=NULL;
      emscripten_cancel_main_loop();
    }
    return;
  }
#endif
  int drew = advance(app, 0);
  if (drew > 0) {
    (void)render_frame(app, NULL);
    Pane *p = editor_visible(app) ? app->text_pane : NULL;
    SDL_Rect box = p ? editor_frame(app) : (SDL_Rect){0};
    SDL_Color ink = app->theme->ink;
    int search = p && p->search_on;
    rf_web_editor(p ? editor_value(p) : NULL, box.x, box.y, box.w, box.h,
                  app->viewport_w, app->height, (ink.r << 16) | (ink.g << 8) | ink.b,
                  search ? RF_SMALL_SIZE - 1 : draft_limit(p), search);
  }
  /* No pthread join on the browser main thread. The page owns the base NOC
   * runtime; keep the event loop live while the media lane drains JS work. */
  if (drew < 0) {
    web_wheel_install(NULL);
#ifdef RF_HELM_MEDIA
    (void)emscripten_set_visibilitychange_callback(NULL,EM_FALSE,NULL);
    media_stop(app);
#else
    browser_app = NULL;
    emscripten_cancel_main_loop();
#endif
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
  int64_t latest = (int64_t)time(NULL);
  for (int module = RF_MESS; rc == SQLITE_OK && module <= RF_FLOOR; ++module) {
    for (int i = 0; rc == SQLITE_OK && i < 120; ++i) {
      char thread[24];
      char title[RF_TITLE_SIZE];
      (void)snprintf(thread, sizeof thread, "preview-%03d", i);
      if (i < 5 && module == RF_MESS)
        (void)snprintf(title, sizeof title, "%s", titles[i]);
      else
        (void)snprintf(title, sizeof title, "%s %03d",
                       module == RF_MESS ? "MESS chat" : "FLOOR session", i + 1);
      rc = rf_store_thread(store, (RFModule)module, thread, latest - i * 900, title);
      if (rc==SQLITE_OK && module==RF_MESS) {
        static const char *const services[]={"line","imessage","sms","matrix"};
        rc=rf_store_thread_meta(store,RF_MESS,thread,services[i%SDL_arraysize(services)],"chat",i%17==0);
      }
      int total = i == 0 ? 12000 : 12;
      for (int j = 0; rc == SQLITE_OK && j < total; ++j) {
        char event[24];
        (void)snprintf(event, sizeof event, "log-%05d", j);
        const char *author = module == RF_MESS ? (j % 2 ? "Ada" : "Sparks") :
          (j % 2 ? "Coordinator" : "Worker");
        rc = rf_store_entry(store, (RFModule)module, thread, event, j, author,
                            (module == RF_MESS ? chat : floor)[j % 5]);
        if (rc == SQLITE_OK && module == RF_MESS && j % 2)
          rc = rf_store_owner(store, thread, NULL, event, 1);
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
#if defined(__IPHONEOS__) && defined(RF_REC_BENCHMARK)
  char logpath[2048];
  const char *home = getenv("HOME");
  if (!home || snprintf(logpath, sizeof logpath, "%s/Documents/test.refainery.helmbench.trace", home) >= (int)sizeof logpath ||
      !(boot_log = fopen(logpath, "w"))) return 1;
  boot("bench: pid %ld\n",(long)getpid());
  /* Scripted input doesn't reset UIKit's idle timer. This is HELMbench
   * only; re-enable normal auto-lock once the journey has finished. */
  (void)SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED,"1");
#elif defined(__IPHONEOS__)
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
#ifdef RF_REC_BENCHMARK
  if (argc > 1) return 2; /* Never populate a user-supplied database. */
  (void)argv;
#endif
#if !defined(RF_REC_BENCHMARK) || defined(__IPHONEOS__)
  const char *path = ":memory:";
#endif
  const char *snapshot = NULL;
  int snapshot_chat = 0;
#ifdef RF_MAC
  int connect_profile = 0;
#endif
#ifndef RF_REC_BENCHMARK
  for (int i = 1; i < argc; ++i) {
#ifdef RF_MAC
    /* Tiger Launch Services passes the process serial number to GUI apps. */
    if (i == 1 && !strncmp(argv[i], "-psn_", 5)) continue;
    if (!strcmp(argv[i], "--connect")) { connect_profile = 1; continue; }
#endif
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
#endif
#ifdef RF_MAC
  if (connect_profile && (snapshot || strcmp(path, ":memory:"))) {
    fprintf(stderr, "--connect cannot be combined with a preview database or snapshot\n");
    return 2;
  }
#endif
#ifdef __IPHONEOS__
  SDL_version version;
  SDL_GetVersion(&version);
  boot("boot: SDL %u.%u.%u application=%s\n", version.major, version.minor,
       version.patch, rf_ios_wait_for_foreground());
#endif
#ifdef __APPLE__
  rf_file_cleanup();
#endif
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) {
    SDL_Log("SDL init: %s", SDL_GetError());
    return 1;
  }
  (void)SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
#if defined(__IPHONEOS__)
  (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
#endif
#ifdef RF_HELM_MEDIA
  /* The platform video layer is below the SDL drawable. */
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE,8);
  SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,8);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,8);
#endif
  boot("boot: sdl-init-ok\n");
  int initial_width = WIDTH, initial_height = HEIGHT;
#ifdef RF_MAC
  SDL_Rect desktop;
  if (!SDL_GetDisplayUsableBounds(0, &desktop)) {
    initial_width = SDL_min(3 * MIN_PANE, desktop.w - 32);
    initial_height = SDL_min(HEIGHT, desktop.h - 48);
  }
#endif
  SDL_Window *window = SDL_CreateWindow("refAInery", SDL_WINDOWPOS_CENTERED,
    SDL_WINDOWPOS_CENTERED, initial_width, initial_height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
  boot("boot: window=%p\n", (void *)window);
#ifdef RF_IOS_ACCOUNT
  const RFTheme *edit_account = NULL;
start_session: ;
#endif
  App *app = calloc(1, sizeof *app);
  if (app) app->pane = &app->panes[HOME];
  char *pref = NULL;
  int status = 1;
  if (!window || !app) goto cleanup;
#if defined(RF_REC_BENCHMARK) && !defined(__IPHONEOS__)
  SDL_SetWindowSize(window,320,548); /* Match the phone's logical content area, not Retina pixels. */
#endif
  app->window = window;
  app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!app->renderer) boot("boot: renderer-acc err=%s\n", SDL_GetError());
  if (!app->renderer) app->renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  boot("boot: renderer=%p err=%s\n", (void *)app->renderer, SDL_GetError());
  if (!app->renderer) goto cleanup;
#if defined(__IPHONEOS__) || defined(RF_MAC) || defined(RF_REC_BENCHMARK) || (defined(__EMSCRIPTEN__) && defined(RF_NOC_CLIENT))
  char local_path[2048];
#endif
#if defined(RF_REC_BENCHMARK) && !defined(__IPHONEOS__)
  if (!bench_host_path(local_path,sizeof local_path)) goto cleanup;
  const char *path = local_path;
#endif
#if defined(__EMSCRIPTEN__) && defined(RF_NOC_CLIENT)
  if (!app) goto cleanup;
  int mode = rf_noc_worker_config(&app->noc, NULL, local_path, sizeof local_path);
  if (mode < 0) { SDL_SetError("Invalid browser NOC profile"); goto cleanup; }
  app->networked = mode;
  if (mode) path = local_path;
#endif
#ifdef RF_MAC
  if (connect_profile) {
    pref = SDL_GetPrefPath("refAInery", "HELM");
    if (!pref || rf_noc_worker_config(&app->noc, pref, local_path, sizeof local_path) != 1) {
      SDL_SetError("--connect requires a valid private noc.profile in HELM Application Support");
      goto cleanup;
    }
    app->networked = 1;
    path = local_path;
  }
#endif
#if defined(__IPHONEOS__)
  rf_ios_prepare_view(window);
  if (!strcmp(path, ":memory:")) {
    pref = SDL_GetPrefPath("refAInery", "FoundryPreview");
    if (!pref) goto cleanup;
#if defined(RF_NOC_CLIENT) && !defined(RF_REC_BENCHMARK)
    if (!app) goto cleanup;
#ifdef RF_IOS_ACCOUNT
    const RFTheme *edit = edit_account;
    edit_account = NULL;
    if (!rf_ios_account(window, edit)) goto cleanup;
#endif
    int mode = rf_noc_worker_config(&app->noc, pref, local_path, sizeof local_path);
#ifdef RF_IOS_ACCOUNT
    if (!mode) goto cleanup;
#endif
    if (mode < 0) { SDL_SetError("Invalid native NOC profile"); goto cleanup; }
    app->networked = mode;
#endif
    if (!app || !app->networked) {
#ifdef RF_REC_BENCHMARK
      if (!bench_ios_path(local_path,sizeof local_path,pref,home)) goto cleanup;
#else
      int length = snprintf(local_path, sizeof local_path, "%sfixture.sqlite", pref);
      if (length < 0 || (size_t)length >= sizeof local_path) goto cleanup;
#endif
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
  boot("boot: store-open path=%s\n", path);
  rf_store_trace = trace_stage;
  int open_rc = rf_store_open(&app->store, path);
  boot("boot: store-open-rc=%d\n", open_rc);
  if (open_rc != SQLITE_OK) goto cleanup;
#ifdef RF_REC_BENCHMARK
  if (!bench_seed(app, path)) { bench_error(app,"fixture failed"); goto cleanup; }
#endif
#if defined(RF_SYSTEM_TEST) || defined(RF_REC_BENCHMARK)
  sqlite3_trace_v2(app->store.db,SQLITE_TRACE_STMT,count_statement,NULL);
#endif
  rf_store_trace = NULL;
  boot("boot: store-open-ok\n");
  if (!app->networked) (void)seed(&app->store);
  apply_theme(app, saved_theme(app));
  app->animate_feedback = !snapshot;
  layout(app, window);
  SDL_StopTextInput();
#ifdef RF_NOC_CLIENT
  if (app->noc) cache_boot_begin(app);
  else
#endif
    first_home(app);
#if defined(RF_HELM_MEDIA) && defined(RF_REC_BENCHMARK)
  if (app->noc || app->media_worker || app->media_session || app->media_mounted) {
    bench_error(app,"unexpected connected startup"); goto cleanup;
  }
#endif
#if defined(__EMSCRIPTEN__)
  if (!snapshot) {
    browser_app = app;
    web_wheel_install(app);
    rf_web_observe_viewport();
#ifdef RF_NOC_CLIENT
    app->navigation.read=rf_web_location;
    app->navigation.write=rf_web_history;
#ifdef RF_HELM_MEDIA
    EmscriptenVisibilityChangeEvent initial={0};
    if (emscripten_get_visibility_status(&initial)==EMSCRIPTEN_RESULT_SUCCESS)
      (void)browser_visibility(0,&initial,app);
    (void)emscripten_set_visibilitychange_callback(app,EM_FALSE,browser_visibility);
#endif
#endif
    emscripten_set_main_loop_arg(browser_frame, app, 0, 1);
  }
#endif
  Uint32 pace_origin = SDL_GetTicks();
  Uint32 deadline = pace_origin + 6000;
#ifdef RF_TRACE_FRAMES
  unsigned presents = 0;
  Uint32 idle_since = 0;
  int idle = 0;
#endif
  SDL_RendererInfo info = { 0 };
  (void)SDL_GetRendererInfo(app->renderer, &info);
  int enter_snapshot_chat=snapshot_chat;
  status = 0;
  for (;;) {
    if (enter_snapshot_chat
#ifdef RF_NOC_CLIENT
        && app->cache_boot==CACHE_READY
#endif
       ) {
      SDL_Rect card=card_box(app,0);
      click(app,card.x+1,card.y+1);
      enter_snapshot_chat=0;
    }
#if defined(RF_REC_BENCHMARK) || defined(RF_BENCHMARK)
    Uint32 started = SDL_GetTicks();
#endif
#ifdef RF_REC_BENCHMARK
    bench_tick(app, started);
#ifndef __IPHONEOS__
    if (rec_bench.state == FINISHED) {
      status = rec_bench.action != bench_action_count();
      break;
    }
#endif
#endif
#ifdef RF_BENCHMARK
    app->bench.started = SDL_GetPerformanceCounter();
    app->bench.sql = app->bench.fetches = app->bench.misses = 0;
    if (!snapshot && !app->background) benchmark_step(app, started);
#endif
    int redraw = advance(app, snapshot_chat);
    if (redraw < 0) break;
#ifdef RF_IOS_ACCOUNT
    if (app->edit_account) {
      if (draft_flush(app)) { edit_account = app->theme; break; }
      app->edit_account = app->sync_open = 0;
      app->dirty = 1;
    }
#endif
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
#ifdef __IPHONEOS__
      if (editor_visible(app)) {
        SDL_Rect box = editor_frame(app);
        box.y += app->viewport_top;
        if (!rf_ios_editor_show(window, app, box, app->viewport_w, app->viewport_h,
                                app->theme->ink, editor_value(app->text_pane), app->text_pane->search_on)) {
          stop_text(app);
          app->pane->notice = "Cannot open keyboard";
          app->dirty = 1;
        }
      } else rf_ios_editor_close();
#endif
#ifdef RF_TRACE_FRAMES
      ++presents;
#endif
    }
#if defined(__IPHONEOS__) && defined(RF_HELM_MEDIA)
    rf_ios_media_ui_yield();
#endif
    Uint32 now = SDL_GetTicks();
    if (snapshot && SDL_TICKS_PASSED(now, deadline)) { status = 1; break; }
    int wait = native_frame_wait(app, pace_origin, now, redraw && (info.flags & SDL_RENDERER_PRESENTVSYNC));
    if (!app->background) {
      if (app->sync_open && (wait<0 || wait>1000)) wait=1000;
      if (app->leaf>=WORKSPACE_DEPTH && app->panes[LIST].module==RF_BUNK &&
          (wait<0 || wait>250)) wait=250;
      for (int i=HOME;i<=app->leaf;++i) {
        Pane *p=&app->panes[i];
        if ((p->copy_result || p->copy_token) && (wait<0 || wait>32)) wait=32;
        if (!p->toast[0] || !p->toast_until) continue;
        int until=SDL_TICKS_PASSED(now,p->toast_until) ? 0 : (int)(p->toast_until-now);
        if (wait<0 || until<wait) wait=until;
      }
      int tap_wait=document_wait_ms(app,now);
      if (tap_wait>=0 && (wait<0 || tap_wait<wait)) wait=tap_wait;
    }
#ifdef RF_HELM_MEDIA
    /* A playback event may arrive after advance, while presenting. */
    if (app->media_player_pending) wait=0;
    if ((app->media_worker || app->media_count) && (wait<0 || wait>100)) wait=100;
#endif
    if (snapshot && (wait < 0 || (Uint32)wait > deadline - now))
      wait = (int)(deadline - now);
#ifdef RF_REC_BENCHMARK
    if (rec_bench.state != FINISHED) {
      int until = SDL_TICKS_PASSED(now, rec_bench.due) ? 0 : (int)(rec_bench.due - now);
#ifdef RF_BENCH_ARTWORK
      if (until>200 && stationary_surface()) until-=200;
#endif
      if (wait < 0 || until < wait) wait = until;
    }
#endif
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
    if (!wait) continue;
    int woke = SDL_WaitEventTimeout(&event, wait);
    if (woke && !input(app, window, &event)) break;
  }
cleanup:
#ifdef RF_BENCH_ARTWORK
  bench_art_close();
#endif
#ifdef RF_IOS_BACKGROUND
  rf_ios_background_stop();
#endif
#ifdef RF_HELM_MEDIA
  if (app) {
    media_stop(app);
    while (!media_drain(app)) { SDL_PumpEvents(); SDL_Delay(10); }
  }
#endif
#ifdef __IPHONEOS__
  rf_ios_editor_close();
  rf_ios_window_theme(window, NULL);
#endif
  if (status) SDL_Log("preview: %s", SDL_GetError());
  if (app) {
    ghost_clear(&app->ghost);
    /* Quit is a composer close too: persist any open draft before the
     * store goes away. */
    draft_flush(app);
#ifdef RF_NOC_CLIENT
    loader_close(app->loader);
    rf_noc_worker_close(app->noc);
#endif
    if (photo_owner==app) photo_owner=NULL;
    rf_store_close(&app->store);
    release_textures(app);
    if (app->renderer) SDL_DestroyRenderer(app->renderer);
    for (int i=LIST;i<=LAST_DEPTH;++i) {
#ifdef RF_HELM_MEDIA
      free(app->panes[i].media);
#endif
      reader_close(&app->panes[i].reader);
      rf_markdown_clear(&app->panes[i].rec.document);
      bunk_clear(&app->panes[i].bunk);
      mail_cleanup(&app->panes[i].mail);
      free(app->panes[i].timeline.keys);
      free(app->panes[i].mail.rows);
      rf_session_clear(&app->panes[i].smodel);
      rf_statistics_clear(&app->panes[i].stats);
      chat_clear(&app->panes[i]);
    }
    free(app);
  }
  SDL_free(pref);
#ifdef RF_IOS_ACCOUNT
  if (!status && edit_account) {
    path = ":memory:";
    goto start_session;
  }
#endif
  if (window) SDL_DestroyWindow(window);
  SDL_Quit();
  return status;
}