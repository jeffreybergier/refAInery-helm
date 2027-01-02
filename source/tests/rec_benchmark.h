/* HELMbench: test-only companion to the native render loop. Drive the same
 * touch router, scheduler and renderer as HELM, without a connected profile. */
#ifdef __IPHONEOS__
#include "bench_state.h"

static int bench_ios_path(char *path, size_t cap, const char *pref, const char *home)
{
#if defined(RF_BENCH_PLAYERS)
  const char *variant="extras-player";
#elif defined(RF_BENCH_EXTRAS)
  const char *variant="extras";
#elif defined(RF_BENCH_PREPARED)
  const char *variant="prepared";
#elif defined(RF_BENCH_HEAVY)
  const char *variant="heavy";
#elif defined(RF_BENCH_ARTWORK)
  const char *variant="artwork";
#elif defined(RF_BENCH_LARGE)
  const char *variant="large";
#elif defined(RF_BENCH_REPLAY)
  const char *variant="replay";
#elif defined(RF_BENCH_DEEP)
  const char *variant="deep";
#else
  const char *variant="standard";
#endif
  const char *root=!strncmp(home,"/private/var/",13) ? home+8 : home;
  const char *dir=!strncmp(pref,"/private/var/",13) ? pref+8 : pref;
  const char *containers="/var/mobile/Containers/Data/Application/";
  size_t len=strlen(root);
  if (strncmp(root,containers,strlen(containers)) || len!=strlen(containers)+36 ||
      strncmp(dir,root,len) || strncmp(dir+len,"/Library/",9)) return 0;
  int n=snprintf(path,cap,"%shelmbench-%s.sqlite",pref,variant);
  if (n<0 || (size_t)n>=cap || !bench_reset_database(path)) return 0;
  boot("bench: fresh-db %s\n",path);
  return 1;
}
#else
#include <unistd.h>

static int bench_host_path(char *path, size_t cap)
{
  /* The host runner provides a disposable directory under build/. Never
   * open a caller-supplied database or use the user's media storage. */
  const char *state=getenv("HELM_BENCH_STATE");
  if (!state || state[0]!='/' || SDL_setenv("XDG_STATE_HOME",state,1)) return 0;
  int n=snprintf(path,cap,"%s/cache.XXXXXX",state);
  if (n<0 || (size_t)n>=cap) return 0;
  int fd=mkstemp(path);
  return fd>=0 && close(fd)==0;
}
#endif

static int bench_window_contains(RFRange rows, int first, int count)
{
  return first>=0 && count>0 && rows.first<rows.end &&
    rows.first>=(size_t)first && rows.end<=(size_t)first+(size_t)count;
}

static int bench_sql(RFStore *store,const char *sql)
{
  int ok=sqlite3_exec(store->db,sql,NULL,NULL,NULL)==SQLITE_OK;
  if (!ok) boot("fixture: %s\n",sqlite3_errmsg(store->db));
  return ok;
}

static RFRange bench_visible_rows(const App *app)
{ return rf_list_range(&app->pane->lv,list_height(app),row_height(app),total_rows(app)); }

static int bench_document_content(const App *app,const RFMarkdown *doc,const char *head,const char *tail)
{
  if (!doc || doc->frame!=app->frame || doc->nblocks<32 || !doc->blocks[0].heading) return 0;
  const char *first=rf_md_copy(doc,0),*last=rf_md_copy(doc,doc->nblocks-1);
  return first && last && !strcmp(first,head) && !strcmp(last,tail);
}

#include "bench_floor.h"
#include "bench_rec.h"
#include "bench_news.h"
#include "bench_mess.h"
#include "bench_bunk.h"

enum { BENCH_ROOM, BENCH_SLIDE, BENCH_TAP, BENCH_DRAG, BENCH_DEEP_DRAG };
#ifdef RF_BENCH_DEEP
#include "bench_deep.h"
#define STRESS(name, leg, layer) {"stress-" name, BENCH_DEEP_DRAG, leg, NULL, layer, 0},
#ifdef RF_BENCH_PREPARED
#define BENCH_TRACE_VERSION "v16"
#elif defined(RF_BENCH_HEAVY)
#define BENCH_TRACE_VERSION "v15"
#elif defined(RF_BENCH_ARTWORK)
#define BENCH_TRACE_VERSION "v14"
#elif defined(RF_BENCH_LARGE)
#define BENCH_TRACE_VERSION "v12"
#elif defined(RF_BENCH_REPLAY)
#define BENCH_TRACE_VERSION "v10"
#else
#define BENCH_TRACE_VERSION "v3"
#endif
#elif defined(RF_BENCH_EXTRAS)
#define STRESS(name, leg, layer)
#ifdef RF_BENCH_PLAYERS
#define BENCH_TRACE_VERSION "v9"
#else
#define BENCH_TRACE_VERSION "v8"
#endif
#else
#define STRESS(name, leg, layer)
#define BENCH_TRACE_VERSION "v2"
#endif
enum { BENCH_DOCUMENT=-1, BENCH_CHAT_BUBBLE=-2, BENCH_MONTH_CHOICE=-3, BENCH_PHOTO_BUBBLE=-4, BENCH_DELEGATE=-5,
       BENCH_SWIPE_UP=1, BENCH_SWIPE_DOWN=-1, BENCH_NUDGE_UP=2 };
enum { BENCH_ACTION_MS=10000, BENCH_SWEEP_MS=220000 };
#ifdef RF_BENCH_LARGE
enum { BENCH_FRAMES=16384, BENCH_SESSIONS=BENCH_GOALS+BENCH_PI_SESSIONS+BENCH_PARTICIPANTS-1 };
#else
enum { BENCH_FRAMES=8192, BENCH_SESSIONS=BENCH_GOALS+BENCH_PI_SESSIONS+1 };
#endif
typedef struct {
  const char *name;
  int kind, target;
  int (*content)(App *);
  int layer, delay_ms;
} BenchStep;

static int bench_home(App *app) { return app->pane->screen==HOME; }

static int bench_sync(App *app)
{
  /* The stopped controls cannot be hit-tested. Wait until the whole sheet
   * (including the cached YouTube failure near the bottom) is on screen. */
  return bench_home(app) && !app->noc && !app->media_worker && app->sync.stopped &&
    !app->overlay.offset && app->youtube_sync.last[0] && app->youtube_sync.reason &&
    !strcmp(app->youtube_sync.reason,"Network failure");
}

/* Targets are real control IDs or geometry from the painted document/chat.
 * A drag specifies finger direction; layer describes the destination surface. */
static const BenchStep journey_controls[] = {
  {"rec", BENCH_ROOM, ELEM_REC, bench_rec_menu, 0, 0},
  {"podcasts", BENCH_SLIDE, ELEM_ROWS+1, bench_podcasts, 0, 0},
  {"up-next", BENCH_SLIDE, ELEM_ROWS, bench_episodes, 0, 0},
  {"notes", BENCH_SLIDE, ELEM_ROWS, bench_notes, 0, 0},
  {"back-to-episodes", BENCH_SLIDE, ELEM_BACK, bench_episodes, 0, 0},
#ifdef RF_BENCH_LARGE
  STRESS("queue-out", DEEP_QUEUE_OUT, 0)
  STRESS("queue-back", DEEP_QUEUE_BACK, 0)
  {"queue-back", BENCH_SLIDE, ELEM_BACK, bench_podcasts, 0, 0},
  {"podcast-all-episodes", BENCH_SLIDE, ELEM_ROWS+2, bench_large_all, 0, 0},
  {"scroll-all", BENCH_DRAG, BENCH_SWIPE_UP, bench_large_all, 0, 0},
  {"control-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_large_all, 0, 100},
#else
  {"scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_episodes, 0, 0},
  {"control-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_episodes, 0, 100},
#endif
  STRESS("episodes-out", DEEP_POD_OUT, 0)
  STRESS("episodes-back", DEEP_POD_BACK, 0)
  {"back-to-podcasts", BENCH_SLIDE, ELEM_BACK, bench_podcasts, 0, 0},
  {"back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"podcasts-warm", BENCH_SLIDE, ELEM_ROWS+1, bench_podcasts, 0, 0},
  /* Compare with back-to-rec: a blocked UI thread must miss the whole slide. */
  {"control-back", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 220},
};

static const BenchStep journey[] = {
  {"youtube", BENCH_SLIDE, ELEM_ROWS+2, bench_youtube, 0, 0},
  {"youtube-playlist", BENCH_SLIDE, ELEM_ROWS, bench_playlist, 0, 0},
  {"youtube-playlist-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_playlist, 0, 0},
  STRESS("playlist-out", DEEP_VIDEO_OUT, 0)
  STRESS("playlist-back", DEEP_VIDEO_BACK, 0)
  {"back-to-youtube", BENCH_SLIDE, ELEM_BACK, bench_youtube, 0, 0},
  {"youtube-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_youtube, 0, 0},
  {"youtube-back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"rec-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0},
  {"floor-menu", BENCH_ROOM, ELEM_FLOOR, bench_floor_menu, 0, 0},
  {"floor-goals", BENCH_SLIDE, ELEM_ROWS+1, bench_goals, 0, 0},
  {"floor-goal", BENCH_SLIDE, ELEM_ROWS, bench_chat, 0, 0},
  {"floor-markdown", BENCH_TAP, BENCH_DOCUMENT, bench_markdown_top, PRESENT_TEXT, 0},
  {"floor-markdown-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_markdown, PRESENT_TEXT, 0},
  STRESS("markdown-out", DEEP_MD_OUT, PRESENT_TEXT)
  STRESS("markdown-mid", DEEP_MD_MID, PRESENT_TEXT)
  STRESS("markdown-far", DEEP_MD_FAR, PRESENT_TEXT)
  STRESS("markdown-end", DEEP_MD_END, PRESENT_TEXT)
  STRESS("markdown-return-far", DEEP_MD_RETURN_FAR, PRESENT_TEXT)
  STRESS("markdown-return-mid", DEEP_MD_RETURN_MID, PRESENT_TEXT)
  STRESS("markdown-return-near", DEEP_MD_RETURN_NEAR, PRESENT_TEXT)
  STRESS("markdown-top", DEEP_MD_TOP, PRESENT_TEXT)
  {"floor-markdown-done", BENCH_TAP, ELEM_CLOSE_TEXT, bench_chat, 0, 0},
  {"floor-markdown-warm", BENCH_TAP, BENCH_DOCUMENT, bench_markdown_top, PRESENT_TEXT, 0},
  {"floor-markdown-warm-done", BENCH_TAP, ELEM_CLOSE_TEXT, bench_chat, 0, 0},
  {"floor-chat-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_chat, 0, 0},
  STRESS("chat-older", DEEP_CHAT_OLDER, 0)
  STRESS("chat-newer", DEEP_CHAT_NEWER, 0)
  STRESS("chat-reverse", DEEP_CHAT_REVERSE, 0)
  {"floor-tiers", BENCH_TAP, ELEM_TIER, bench_tiers, PRESENT_MENU, 0},
  {"floor-tiers-done", BENCH_TAP, ELEM_TIER2, bench_chat, 0, 0},
#ifdef RF_BENCH_LARGE
  {"floor-select-participant", BENCH_SLIDE, BENCH_DELEGATE, bench_worker, 0, 0},
  {"floor-worker-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_worker, 0, 0},
  {"floor-worker-back", BENCH_SLIDE, ELEM_BACK, bench_chat, 0, 0},
#endif
  {"floor-back-to-goals", BENCH_SLIDE, ELEM_BACK, bench_goals, 0, 0},
  {"floor-goals-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_goals, 0, 0},
  STRESS("goals-out", DEEP_GOALS_OUT, 0)
  STRESS("goals-back", DEEP_GOALS_BACK, 0)
  {"floor-scope", BENCH_SLIDE, ELEM_BACK, bench_floor_menu, 0, 0},
  {"floor-pi-sessions", BENCH_SLIDE, ELEM_ROWS+2, bench_sessions, 0, 0},
  {"floor-pi-session", BENCH_SLIDE, ELEM_ROWS, bench_pi, 0, 0},
#ifdef RF_BENCH_LARGE
  {"floor-pi-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_pi, 0, 0},
#endif
  {"floor-back-to-sessions", BENCH_SLIDE, ELEM_BACK, bench_sessions, 0, 0},
  {"floor-sessions-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_sessions, 0, 0},
  {"floor-menu-back", BENCH_SLIDE, ELEM_BACK, bench_floor_menu, 0, 0},
  {"floor-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0}
};

/* Keep the deep run focused on the five stressed surfaces and both controls.
 * The rest of the default sweep would contend for the same bounded budget. */
static const BenchStep journey_tail[] = {
  {"mess", BENCH_ROOM, ELEM_MESS, bench_mess_menu, 0, 0},
  {"mess-chats", BENCH_SLIDE, ELEM_ROWS, bench_mess_list, 0, 0},
  {"mess-chat", BENCH_SLIDE, ELEM_ROWS, bench_mess_chat, 0, 0},
  {"mess-message", BENCH_TAP, BENCH_CHAT_BUBBLE, bench_mess_body, PRESENT_TEXT, 0},
  {"mess-quote", BENCH_TAP, ELEM_QUOTE, bench_mess_quote, PRESENT_REPLY, 0},
  {"mess-thread", BENCH_TAP, ELEM_THREADOPEN, bench_mess_thread, 0, 0},
  {"mess-thread-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_mess_thread, 0, 0},
  {"mess-back-to-chat", BENCH_TAP, ELEM_BACK, bench_mess_chat, 0, 0},
  {"mess-chat-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_mess_chat, 0, 0},
  {"mess-back-to-chats", BENCH_SLIDE, ELEM_BACK, bench_mess_list, 0, 0},
  {"mess-chats-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_mess_list, 0, 0},
  {"mess-back-to-menu", BENCH_SLIDE, ELEM_BACK, bench_mess_menu, 0, 0},
  {"mail-accounts", BENCH_SLIDE, ELEM_ROWS+CHAT_DESTINATIONS+1, bench_mail_accounts, 0, 0},
  {"mail-folders", BENCH_SLIDE, ELEM_ROWS, bench_mail_folders, 0, 0},
  {"mail-inbox", BENCH_SLIDE, ELEM_ROWS, bench_mail_inbox, 0, 0},
  {"mail-reader", BENCH_SLIDE, ELEM_ROWS, bench_mail_reader, 0, 0},
  {"mail-reader-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_mail_reader, 0, 0},
  {"mail-back-to-inbox", BENCH_SLIDE, ELEM_BACK, bench_mail_inbox, 0, 0},
  {"mail-inbox-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_mail_inbox, 0, 0},
  {"mail-back-to-folders", BENCH_SLIDE, ELEM_BACK, bench_mail_folders, 0, 0},
  {"mail-back-to-accounts", BENCH_SLIDE, ELEM_BACK, bench_mail_accounts, 0, 0},
  {"mail-back-to-mess", BENCH_SLIDE, ELEM_BACK, bench_mess_menu, 0, 0},
  {"mess-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0},
  {"bunk", BENCH_ROOM, ELEM_BUNK, bench_bunk_menu, 0, 0},
  {"bunk-contacts", BENCH_SLIDE, ELEM_ROWS, bench_contacts, 0, 0},
  {"bunk-contact-sections", BENCH_TAP, BUNK_INDEX, bench_sections, 0, 0},
  {"bunk-sections-done", BENCH_TAP, BUNK_DONE, bench_contacts, 0, 0},
  {"bunk-contact", BENCH_SLIDE, ELEM_ROWS, bench_contact, 0, 0},
  {"bunk-contact-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_contact, 0, 0},
  /* BUNK discards private content immediately but slides the restored
   * parent into view. Only the final return to Home has no slide. */
  {"bunk-back-to-contacts", BENCH_SLIDE, ELEM_BACK, bench_contacts, 0, 0},
  {"bunk-contacts-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_contacts, 0, 0},
  {"bunk-contacts-back", BENCH_SLIDE, ELEM_BACK, bench_bunk_menu, 0, 0},
  {"bunk-calendar", BENCH_SLIDE, ELEM_ROWS+1, bench_calendar, 0, 0},
  {"bunk-calendar-sources", BENCH_TAP, BUNK_CALENDARS, bench_calendars, 0, 0},
  {"bunk-sources-done", BENCH_TAP, BUNK_DONE, bench_calendar, 0, 0},
  {"bunk-month-picker", BENCH_TAP, BUNK_MONTH, bench_months, 0, 0},
  {"bunk-month-picker-done", BENCH_TAP, BUNK_DONE, bench_calendar, 0, 0},
  {"bunk-occurrence", BENCH_SLIDE, ELEM_ROWS, bench_occurrence, 0, 0},
  {"bunk-back-to-calendar", BENCH_SLIDE, ELEM_BACK, bench_calendar, 0, 0},
  {"bunk-agenda-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_calendar, 0, 0},
  {"bunk-calendar-back", BENCH_SLIDE, ELEM_BACK, bench_bunk_menu, 0, 0},
  {"bunk-home", BENCH_TAP, ELEM_BACK, bench_home, 0, 0},
  {"rec-extras", BENCH_ROOM, ELEM_REC, bench_rec_menu, 0, 0},
  {"news-feeds", BENCH_SLIDE, ELEM_ROWS, bench_news_feeds, 0, 0},
  {"news-feed", BENCH_SLIDE, ELEM_ROWS+2, bench_news_articles, 0, 0},
  {"news-article", BENCH_SLIDE, ELEM_ROWS, bench_article, 0, 0},
  {"news-article-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_article, 0, 0},
  {"news-back-to-feed", BENCH_SLIDE, ELEM_BACK, bench_news_articles, 0, 0},
  {"news-feed-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_news_articles, 0, 0},
  {"news-back-to-feeds", BENCH_SLIDE, ELEM_BACK, bench_news_feeds, 0, 0},
  {"news-back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"youtube-for-dialog", BENCH_SLIDE, ELEM_ROWS+2, bench_youtube, 0, 0},
  {"youtube-dialog-playlist", BENCH_SLIDE, ELEM_ROWS, bench_playlist, 0, 0},
  {"youtube-video-dialog", BENCH_TAP, ELEM_ROWS, bench_video_dialog, PRESENT_VIDEO, 0},
  {"youtube-dialog-cancel", BENCH_TAP, ELEM_VIDEO_DISMISS, bench_playlist, 0, 0},
  {"dialog-back-to-youtube", BENCH_SLIDE, ELEM_BACK, bench_youtube, 0, 0},
  {"dialog-back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"storage", BENCH_SLIDE, ELEM_ROWS+3, bench_storage, 0, 0},
  {"storage-back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"rec-extras-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0},
  {"sync-status", BENCH_TAP, ELEM_SYNC, bench_sync, PRESENT_SYNC, 0},
  {"sync-done", BENCH_TAP, ELEM_SYNC_CLOSE, bench_home, 0, 0}
};

#ifdef RF_BENCH_EXTRAS
#include "bench_extras.h"
#ifdef RF_BENCH_PLAYERS
#include "bench_players.h"
#endif
#endif

/* The normal comparison actions and both delay controls are shared. */
static unsigned bench_action_count(void)
{
  unsigned common=SDL_arraysize(journey_controls);
#if defined(RF_BENCH_PLAYERS)
  return common+SDL_arraysize(journey_extras)+SDL_arraysize(journey_players);
#elif defined(RF_BENCH_EXTRAS)
  return common+SDL_arraysize(journey_extras);
#elif defined(RF_BENCH_DEEP)
  return common+SDL_arraysize(journey);
#else
  return common+SDL_arraysize(journey)+SDL_arraysize(journey_tail);
#endif
}

static const BenchStep *bench_step(unsigned i)
{
  if (i<SDL_arraysize(journey_controls)) return journey_controls+i;
  i-=SDL_arraysize(journey_controls);
#ifdef RF_BENCH_EXTRAS
#ifdef RF_BENCH_PLAYERS
  if (i>=SDL_arraysize(journey_extras)) return journey_players+(i-SDL_arraysize(journey_extras));
#endif
  return journey_extras+i;
#else
  if (i>=SDL_arraysize(journey)) return journey_tail+(i-SDL_arraysize(journey));
  return journey+i;
#endif
}

/* State 0: not ready, 1: intended content shown, 2: shown and settled. */
typedef struct {
  Uint64 elapsed, update, draw, present;
  int slide, pos, state;
  unsigned sql, bakes, action;
#ifdef RF_BENCH_DEEP
  BenchViewport viewport;
#endif
#ifdef RF_BENCH_ARTWORK
  BenchArtFrame art;
#endif
} BenchFrame;

static struct {
  enum { PAUSE, PRESSED, ACTIVE, FINISHED } state;
  Uint32 due, start_ms, sweep_ms;
  Uint64 started, tick, hz, clock_ns;
  unsigned action, n;
  int x, y, travel, origin, delayed;
#ifdef RF_BENCH_DEEP
  struct {
    Uint32 down;
    int strokes, sampled, origin, first, window, refills, missing, marks, reached;
  } deep;
#endif
  BenchFrame frames[BENCH_FRAMES];
} rec_bench;

static int bench_seed(App *app, const char *path)
{
  RFStore *store=&app->store;
  if (!rf_noc_outbox_init(store) || !bench_rec_seed(app) || !bench_floor_seed(store) ||
      !bench_mess_seed(store) || !bench_bunk_seed(store) || !bench_news_seed(store)) return 0;
#ifdef RF_BENCH_LARGE
  if (!bench_large_check(store->db)) return 0;
#endif
#ifdef RF_BENCH_ARTWORK
  if (!bench_art_start(app,path,BENCH_VIDEOS+BENCH_PLAYLISTS)) return 0;
#endif
#ifdef RF_BENCH_EXTRAS
  if (!bench_extras_seed(store) || !bench_photo_seed(app)) return 0;
#endif
#if defined(RF_BENCH_LARGE) || defined(RF_BENCH_EXTRAS)
  if (sqlite3_exec(store->db,"UPDATE sessions SET m_parent='" BENCH_ROOT "' WHERE key='" BENCH_CHILD "';"
      "UPDATE entries SET agent_ref='review' WHERE module=2 AND thread='" BENCH_ROOT "' AND id LIKE 'bench-message-%'",
      NULL,NULL,NULL)!=SQLITE_OK) return 0;
#endif
#ifdef RF_BENCH_PLAYERS
  if (!bench_players_reset(app)) return 0;
#endif
  app->networked=1;
  app->loader=loader_open(path);
  if (!app->loader) return 0;
  rec_bench.hz=SDL_GetPerformanceFrequency();
  Uint64 start=SDL_GetPerformanceCounter();
  for (int i=0; i<10000; ++i) (void)SDL_GetPerformanceCounter();
  rec_bench.clock_ns=(SDL_GetPerformanceCounter()-start)*100000/rec_bench.hz;
  rec_bench.sweep_ms=SDL_GetTicks();
  rec_bench.due=rec_bench.sweep_ms+RF_FACTORY_ACTIVE_MS+500;
  return 1;
}

static int bench_phases(const BenchStep *s)
{
  if (s->kind!=BENCH_ROOM && s->kind!=BENCH_SLIDE) return 0;
  return s->target==ELEM_BACK ? rf_motion_slide_phases(s->kind==BENCH_ROOM) : RF_PUSH_PHASES;
}

#ifdef RF_BENCH_ARTWORK
#define ART_FORMAT "%llu %llu %llu %llu %llu "
#define ART_VALUES(f) (unsigned long long)(f)->art.ticks[0],(unsigned long long)(f)->art.ticks[1], \
  (unsigned long long)(f)->art.ticks[2],(unsigned long long)(f)->art.ticks[3],(unsigned long long)(f)->art.ticks[4],
#else
#define ART_FORMAT ""
#define ART_VALUES(f)
#endif

static void bench_flush(App *app)
{
  SDL_RendererInfo info={0};
  SDL_GetRendererInfo(app->renderer,&info);
  boot("perf: begin %llu %s %d %d %d %d %llu " BENCH_TRACE_VERSION " %d %d %d %d %d\n", (unsigned long long)rec_bench.hz,
       info.name,!!(info.flags & SDL_RENDERER_PRESENTVSYNC),app->width,app->height,
       BENCH_EPISODES,(unsigned long long)rec_bench.clock_ns,BENCH_GOALS,
       BENCH_SESSIONS,BENCH_MESSAGES,BENCH_PLAYLISTS,BENCH_VIDEOS);
#ifdef RF_BENCH_ARTWORK
  bench_art_stop();
  boot("perf: artwork %u %u %u %u %u %u %u %u %u %u %u\n",bench_art.podcast,bench_art.youtube,bench_art.errors,
       bench_art.draws[0],bench_art.attempts[0],bench_art.draws[1],bench_art.attempts[1],
       bench_art.draws[2],bench_art.attempts[2],bench_art.draws[3],bench_art.attempts[3]);
#ifdef RF_BENCH_PREPARED
  boot("perf: variants %d %lld %d\n",bench_art.variants,(long long)bench_art.variant_bytes,bench_art.misses);
#endif
  boot("perf: cache %lld\n",(long long)bench_art.bytes);
  art_report();
#endif
  for (unsigned i=0; i<rec_bench.n; ++i) {
    const BenchFrame *f=&rec_bench.frames[i];
    unsigned j=f->action;
    const BenchStep *s=bench_step(j);
#ifdef RF_BENCH_DEEP
    if (s->kind==BENCH_DEEP_DRAG) {
      const BenchDeepLeg *leg=deep_legs+s->target;
      if (!i || rec_bench.frames[i-1].action!=j)
        boot("perf: action %s 0 0 deep %d %d %d\n",s->name,leg->aim,leg->min_refills,leg->required_marks);
      const BenchViewport *v=&f->viewport;
      boot("perf: frame " ART_FORMAT "%llu %llu %llu %llu %d %d %u %u %d %d %d %d %d %d\n",ART_VALUES(f)
           (unsigned long long)f->elapsed,(unsigned long long)f->update,
           (unsigned long long)f->draw,(unsigned long long)f->present,
           f->slide,f->pos,f->sql,f->bakes,f->state,v->first,v->end,v->window,v->missing,v->marks);
      continue;
    }
#endif
    if (!i || rec_bench.frames[i-1].action!=j) {
      const char *kind=s->kind==BENCH_TAP ? "tap" : s->kind==BENCH_DRAG ? "drag" : "slide";
      boot("perf: action %s %d %d %s\n",s->name,bench_phases(s),s->delay_ms,kind);
    }
    boot("perf: frame " ART_FORMAT "%llu %llu %llu %llu %d %d %u %u %d\n",ART_VALUES(f)
         (unsigned long long)f->elapsed,(unsigned long long)f->update,
         (unsigned long long)f->draw,(unsigned long long)f->present,
         f->slide,f->pos,f->sql,f->bakes,f->state);
  }
}

static void bench_complete(App *app)
{
  (void)app;
#ifdef RF_BENCH_PLAYERS
  if (app->media_session) {
    /* Done dismisses the screen, not the session. End the synthetic audio
     * once observations are finished, including on a benchmark error. */
    (void)rf_media_session_command(app->media_session,&(RFMediaCommand){.kind=RF_MEDIA_STOP});
    if (app->player.open) player_done(app);
  }
#endif
#ifdef RF_BENCH_ARTWORK
  bench_art_close();
#endif
  rec_bench.state=FINISHED;
#ifdef __IPHONEOS__
  (void)SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED,"0");
#endif
}

static void bench_error(App *app, const char *reason)
{
  if (rec_bench.n) bench_flush(app);
  const Pane *p=app->pane;
  const BenchStep *s=bench_step(rec_bench.action);
  char progress[144]="";
#ifdef RF_BENCH_DEEP
  if (s->kind==BENCH_DEEP_DRAG)
    snprintf(progress,sizeof progress," deep rows=%d->%d refills=%d missing=%d marks=%d strokes=%d",
             rec_bench.deep.origin,rec_bench.deep.first,rec_bench.deep.refills,
             rec_bench.deep.missing,rec_bench.deep.marks,rec_bench.deep.strokes);
#endif
#ifdef RF_BENCH_PLAYERS
  if (app->media_session || app->media_player_error<0) {
    RFMediaSessionView v=player_view(app);
    snprintf(progress,sizeof progress," player state=%d error=%d adapter=%d pos=%lld rate=%g notice=%.48s",
             v.state,v.error,app->media_player_error,(long long)v.position_ms,v.rate,p->notice ? p->notice : "");
  }
#endif
  boot("perf: error step=%u action=%s %s (screen=%d module=%d workspace=%d layer=%d overlay=%d rows=%ld)%s\n",
       rec_bench.action,s->name,reason,p->screen,p->module,p->workspace,
       pane_layer(p),app_layer(app),p->count,progress);
  bench_complete(app);
}

static int bench_position(const App *app, const BenchStep *s)
{ return s->layer==PRESENT_TEXT ? app->pane->reader.scroll : (int)list_display_pos(app); }

static int bench_press_point(App *app, const BenchStep *s)
{
  SDL_Rect box;
  if (s->kind==BENCH_DRAG || s->kind==BENCH_DEEP_DRAG) {
    if (pane_layer(app->pane)!=s->layer) return 0;
    int direction=s->target;
#ifdef RF_BENCH_DEEP
    if (s->kind==BENCH_DEEP_DRAG) direction=deep_direction(deep_legs+s->target);
#endif
    int top=s->layer==PRESENT_TEXT ? READER_TOP : list_top(app);
    int bottom=s->layer==PRESENT_TEXT ? reader_height(app) : footer_top(app);
    int inset=SDL_min(30,(bottom-top)/5); /* Calendar can leave only one agenda row. */
    rec_bench.x=app->width/2;
    rec_bench.y=direction>0 ? bottom-inset : top+inset;
    /* Expose the first podcast show just below the menu, without flinging
     * past its known row. Still use real moves on the same 400 ms grid. */
    rec_bench.travel=direction==BENCH_NUDGE_UP ? 48 : direction*(bottom-top-2*inset);
    return bottom-top>60;
  }
#ifdef RF_BENCH_PLAYERS
  if (app_layer(app)==PRESENT_PLAYER) {
    if (app->overlay.moving || !bench_player_box(app,s->target,&box)) return 0;
    rec_bench.x=box.x+box.w/2;
    rec_bench.y=box.y+box.h/2;
    return 1;
  }
#endif
  int target=s->target;
#ifdef RF_BENCH_EXTRAS
  if (target==BENCH_MONTH_CHOICE) target=extra_month_control();
  if (target==BENCH_PHOTO_BUBBLE) {
    if (!bench_photo_point(app,&box)) return 0;
  } else
#endif
#if defined(RF_BENCH_LARGE) || defined(RF_BENCH_EXTRAS)
  if (target==BENCH_DELEGATE) {
    if (!bench_delegate_point(app,&box)) return 0;
  } else
#endif
  if (target==BENCH_DOCUMENT) {
    if (!bench_markdown_point(app,&box)) return 0;
  } else if (target==BENCH_CHAT_BUBBLE) {
    if (!bench_mess_reply_point(app,&box)) return 0;
  } else if (app_layer(app)==PRESENT_SYNC) {
    RFControls pass={.find_id=target};
    sync_dialog(app,&pass);
    if (!pass.result) return 0;
    box=pass.frame;
  } else if (!box_for(app,target,&box)) return 0;
  rec_bench.x=box.x+box.w/2;
  rec_bench.y=box.y+box.h/2;
  if (rec_bench.x<0 || rec_bench.x>=app->width || rec_bench.y<0 || rec_bench.y>=app->height) return 0;
  if (app_layer(app)==PRESENT_SYNC) {
    RFControls pass={.x=rec_bench.x,.y=rec_bench.y};
    sync_dialog(app,&pass);
    return pass.result==s->target;
  }
  int id=hit(app,rec_bench.x,rec_bench.y);
  return target<0 ? id>=ELEM_ROWS : id==target;
}

#ifdef RF_BENCH_ARTWORK
/* Check the pauses before, between and after the two long swipes on each
 * surface. No requests, LRU touches or forced redraws from this probe. */
static int stationary_surface(void)
{
  if (rec_bench.state!=PAUSE) return 0;
  const BenchStep *next=bench_step(rec_bench.action);
  const BenchStep *prev=rec_bench.action ? bench_step(rec_bench.action-1) : NULL;
  const BenchStep *leg=next->kind==BENCH_DEEP_DRAG ? next : prev;
  if (!leg || leg->kind!=BENCH_DEEP_DRAG) return 0;
  if (leg->target==DEEP_QUEUE_OUT || leg->target==DEEP_QUEUE_BACK) return 1;
  if (leg->target==DEEP_POD_OUT || leg->target==DEEP_POD_BACK) return 2;
  return 0;
}

static int stationary_covers(App *app,int surface,Uint32 now)
{
  static int observing;
  static unsigned uploads;
  int done=SDL_TICKS_PASSED(now,rec_bench.due);
  if (observing && !done) return 1;
  if (!observing) uploads=bench_art.podcast;
  BenchViewport v=surface==1 ? deep_queue(app) : deep_all(app);
  int expected=0,loaded=0;
  if (!v.missing && !v.wrong) for (int i=v.first;i<v.end;++i) {
    const RFRecRow *row=app->pane->rec.rows+(i-v.window);
    if (!*row->episode.artwork) continue;
    expected++;
    char event[72],key[MEDIA_KEY_SIZE];
    snprintf(event,sizeof event,"podart:%s",row->episode.artwork);
    if (!rf_media_key_of(key,sizeof key,row->id,event,RF_POD_PREVIEW) && media_cache_find(app,key)>=0) loaded++;
  }
  boot("stationary: before=%s %s covers=%d/%d uploads=%u\n",bench_step(rec_bench.action)->name,
       done ? "end" : "start",loaded,expected,bench_art.podcast-uploads);
  if ((done && !observing) || !expected || loaded!=expected || uploads!=bench_art.podcast) return 0;
  observing=!done;
  return 1;
}
#endif

/* Taps start at release, not the preceding press highlight. Drive a fixed
 * trajectory by wall time, coalescing late moves instead of replaying them. */
static void bench_tick(App *app, Uint32 now)
{
  if (rec_bench.state==FINISHED) return;
  /* UIKit may briefly resign active or relayout while launching from
   * SpringBoard. Let the initial warm-up pump those events. Never do
   * this after starting any gesture. */
  if (!rec_bench.action && rec_bench.state==PAUSE && !SDL_TICKS_PASSED(now,rec_bench.due)) return;
  if (app->background) { bench_error(app,"not foreground"); return; }
  if (app->multi || app->width>=app->height) { bench_error(app,"not portrait"); return; }
#ifdef RF_BENCH_ARTWORK
  art_frame=(BenchArtFrame){0};
#endif
  rec_bench.tick=SDL_GetPerformanceCounter();
#ifdef RF_BENCH_ARTWORK
  media_art_take(app);
  art_elapsed(ART_DRAIN,rec_bench.tick);
#endif
  const BenchStep *s=bench_step(rec_bench.action);
  int deep=s->kind==BENCH_DEEP_DRAG, drag=deep || s->kind==BENCH_DRAG;
  if (now-rec_bench.sweep_ms>=BENCH_SWEEP_MS) { bench_error(app,"sweep exceeded deadline"); return; }
  if (rec_bench.state==ACTIVE && now-rec_bench.start_ms>BENCH_ACTION_MS) {
    bench_error(app,"timed out before expected content was presented and settled"); return;
  }
#ifdef RF_BENCH_ARTWORK
  int surface=stationary_surface();
  if (surface && SDL_TICKS_PASSED(now,rec_bench.due-200) && !stationary_covers(app,surface,now)) {
    bench_error(app,"stationary podcast artwork missing or reloading"); return;
  }
#endif
  if (!SDL_TICKS_PASSED(now,rec_bench.due)) return;
  if (rec_bench.state==PAUSE) {
#ifdef RF_BENCH_PLAYERS
    if (s==journey_players) {
      if (!bench_players_start(app)) {
        bench_error(app,"could not publish or mount the offline playback fixtures"); return;
      }
      now=SDL_GetTicks(); /* Fixture setup is outside the measured gesture. */
    }
#endif
    if (!bench_press_point(app,s)) { bench_error(app,"touch target missing or not visible"); return; }
    if (!drag) {
      route_pointer(app,0,rec_bench.x,rec_bench.y,0);
      rec_bench.state=PRESSED;
      rec_bench.due=now+65;
      return;
    }
  }
  if (rec_bench.state!=ACTIVE) {
    rec_bench.state=ACTIVE;
    rec_bench.started=SDL_GetPerformanceCounter();
    rec_bench.start_ms=now;
    rec_bench.delayed=0;
    rec_bench.origin=bench_position(app,s);
    ui_sql=0;
#ifdef RF_BENCH_DEEP
    if (deep) {
      memset(&rec_bench.deep,0,sizeof rec_bench.deep);
      rec_bench.deep.down=now;
      rec_bench.deep.strokes=1;
    }
#endif
    route_pointer(app,drag ? 0 : 2,rec_bench.x,rec_bench.y,0);
    if (s->delay_ms && !drag) SDL_Delay(s->delay_ms);
#ifdef RF_BENCH_DEEP
  } else if (deep && !app->captured && !rec_bench.deep.reached) {
    if (rec_bench.deep.strokes>=DEEP_MAX_STROKES) { bench_error(app,"stroke limit before deep target"); return; }
    if (!bench_press_point(app,s)) { bench_error(app,"deep drag surface disappeared"); return; }
    rec_bench.deep.down=now;
    ++rec_bench.deep.strokes;
    route_pointer(app,0,rec_bench.x,rec_bench.y,0);
#endif
  }
  Uint32 down=rec_bench.start_ms;
  unsigned duration=400;
#ifdef RF_BENCH_DEEP
  if (deep) { down=rec_bench.deep.down; duration=DEEP_STROKE_MS; }
#endif
  if (drag && app->captured && now!=down) {
    unsigned ms=SDL_min(now-down,duration);
    if (s->delay_ms && !rec_bench.delayed && ms>=100) {
      rec_bench.delayed=1;
      SDL_Delay(s->delay_ms);
    }
    int y=rec_bench.y-(int)ms*rec_bench.travel/(int)duration;
    route_pointer(app,1,rec_bench.x,y,0);
    if (ms==duration) route_pointer(app,2,rec_bench.x,y,0);
  }
  if (drag && app->captured) {
    unsigned motion=(now-down)*60/1000+1;
    rec_bench.due=down+(motion*1000+59)/60;
#ifdef RF_BENCH_DEEP
  } else if (deep && !rec_bench.deep.reached) {
    /* Let both lists and readers coast between strokes. */
    rec_bench.due=now+140;
    Uint32 deadline=rec_bench.start_ms+BENCH_ACTION_MS+1;
    if (SDL_TICKS_PASSED(rec_bench.due,deadline)) rec_bench.due=deadline;
#endif
  } else {
    /* Only wake the scheduler to check the deadline; never force a present.
     * A delayed tap or loader event still follows the normal app path. */
    rec_bench.due=rec_bench.start_ms+BENCH_ACTION_MS+1;
  }
  Uint32 limit=rec_bench.sweep_ms+BENCH_SWEEP_MS;
  if (SDL_TICKS_PASSED(rec_bench.due,limit)) rec_bench.due=limit;
}

static int bench_onscreen(App *app, const BenchStep *s)
{
  const Pane *p=app->pane;
  int global=app_layer(app);
  if (global ? global!=s->layer : pane_layer(p)!=s->layer) return 0;
  if (!app->slide) return 1;
  if (app->dir>0) return app->panel_gap<app->width;
  if (app->room_transition) return 0; /* Home is live only after the zoom. */
  /* A slide can start drawing its live rows while they are still offscreen. */
  double t=1.0-(double)app->slide/RF_SLIDE_PHASES;
  return (int)(rf_motion_slide(t)*app->width)>0;
}

static void bench_present(App *app, Uint64 drawing, Uint64 ready)
{
  if (rec_bench.state!=ACTIVE) return;
  Uint64 done=SDL_GetPerformanceCounter();
  if (rec_bench.n==SDL_arraysize(rec_bench.frames)) { bench_error(app,"frame buffer overflow"); return; }
  Uint32 now=SDL_GetTicks();
  if (now-rec_bench.sweep_ms>=BENCH_SWEEP_MS) { bench_error(app,"sweep exceeded deadline"); return; }
  if (now-rec_bench.start_ms>BENCH_ACTION_MS) { bench_error(app,"action exceeded deadline"); return; }
  const Pane *p=app->pane;
  const BenchStep *s=bench_step(rec_bench.action);
  int pos=bench_position(app,s), onscreen=bench_onscreen(app,s), content=0, target=1;
  BenchFrame f={.elapsed=done-rec_bench.started,.update=drawing-rec_bench.tick,.draw=ready-drawing,
    .present=done-ready,.slide=app->slide,.pos=pos,.sql=ui_sql,.bakes=app->ui.misses,.action=rec_bench.action};
#ifdef RF_BENCH_DEEP
  const BenchDeepLeg *leg=s->kind==BENCH_DEEP_DRAG ? deep_legs+s->target : NULL;
  if (leg) {
    BenchViewport v=onscreen ? leg->view(app) : (BenchViewport){.missing=1,.wrong=1};
    if (!rec_bench.deep.sampled) {
      rec_bench.deep.sampled=1;
      rec_bench.deep.origin=v.first;
    } else {
      rec_bench.deep.refills+=deep_direction(leg)*(v.window-rec_bench.deep.window)>0;
    }
    rec_bench.deep.first=v.first;
    rec_bench.deep.window=v.window;
    if (v.missing || v.wrong) { v.missing=1; v.marks=0; }
    rec_bench.deep.missing+=v.missing;
    rec_bench.deep.marks|=v.marks;
    target=rec_bench.deep.reached=deep_target(leg,v) && (!(leg->required_marks&DEEP_HEAD) || !pos);
    content=!v.missing;
    f.viewport=v;
  } else
#endif
  content=onscreen && s->content(app);
  int settled=content && target && !app->slide && !p->presentation.moving && !app->overlay.moving &&
    !app->captured && !p->lv.fling && !p->presentation.touch.view.fling &&
    (s->layer!=PRESENT_TEXT || !p->reader.pending_scroll);
#ifdef RF_BENCH_EXTRAS
  if (s->target==ELEM_FINISH && app->fade) settled=0;
#endif
  f.state=settled ? 2 : content;
#ifdef RF_BENCH_ARTWORK
  f.art=art_frame;
#endif
  rec_bench.frames[rec_bench.n++]=f;
  ui_sql=0;
#ifdef RF_BENCH_DEEP
  if (leg && f.viewport.wrong) { bench_error(app,"wrong fixture content in deep viewport"); return; }
  if (leg && settled && (deep_direction(leg)*(f.viewport.first-rec_bench.deep.origin)<DEEP_MIN_ROWS ||
      rec_bench.deep.refills<leg->min_refills || (rec_bench.deep.marks&leg->required_marks)!=leg->required_marks)) {
    bench_error(app,"insufficient deep-scroll travel, refills or Markdown coverage"); return;
  }
#endif
  if (!settled) return;
  if (s->kind==BENCH_DRAG && abs(pos-rec_bench.origin)<24) { bench_error(app,"drag did not advance content"); return; }
  if (++rec_bench.action==bench_action_count()) {
    bench_flush(app);
    boot("perf: end %u %u\n",rec_bench.action,rec_bench.n);
    bench_complete(app);
  } else {
    rec_bench.state=PAUSE;
    rec_bench.due=SDL_GetTicks()+700;
  }
}
