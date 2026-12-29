/* HELMbench: test-only companion to the native render loop. Drive the same
 * touch router, scheduler and renderer as HELM, without a connected profile. */
#ifndef __IPHONEOS__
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

#include "bench_floor.h"
#include "bench_rec.h"

enum { BENCH_ROOM, BENCH_SLIDE, BENCH_TAP, BENCH_DRAG };
enum { BENCH_DOCUMENT=-1, BENCH_SWIPE_UP=1, BENCH_SWIPE_DOWN=-1 };
typedef struct {
  const char *name;
  int kind, target;
  int (*content)(App *);
  int layer, delay_ms;
} BenchStep;

static int bench_home(App *app) { return app->pane->screen==HOME; }

/* Targets are real control IDs (or the current painted Markdown block).
 * A drag specifies finger direction; layer describes the destination surface. */
static const BenchStep journey[] = {
  {"rec", BENCH_ROOM, ELEM_REC, bench_rec_menu, 0, 0},
  {"podcasts", BENCH_SLIDE, ELEM_ROWS+1, bench_podcasts, 0, 0},
  {"up-next", BENCH_SLIDE, ELEM_ROWS, bench_episodes, 0, 0},
  {"notes", BENCH_SLIDE, ELEM_ROWS, bench_notes, 0, 0},
  {"back-to-episodes", BENCH_SLIDE, ELEM_BACK, bench_episodes, 0, 0},
  {"scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_episodes, 0, 0},
  {"control-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_episodes, 0, 100},
  {"back-to-podcasts", BENCH_SLIDE, ELEM_BACK, bench_podcasts, 0, 0},
  {"back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"podcasts-warm", BENCH_SLIDE, ELEM_ROWS+1, bench_podcasts, 0, 0},
  /* Compare with back-to-rec: a blocked UI thread must miss the whole slide. */
  {"control-back", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 220},
  {"youtube", BENCH_SLIDE, ELEM_ROWS+2, bench_youtube, 0, 0},
  {"youtube-playlist", BENCH_SLIDE, ELEM_ROWS, bench_playlist, 0, 0},
  {"youtube-playlist-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_playlist, 0, 0},
  {"back-to-youtube", BENCH_SLIDE, ELEM_BACK, bench_youtube, 0, 0},
  {"youtube-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_youtube, 0, 0},
  {"youtube-back-to-rec", BENCH_SLIDE, ELEM_BACK, bench_rec_menu, 0, 0},
  {"rec-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0},
  {"floor-goals", BENCH_ROOM, ELEM_FLOOR, bench_goals, 0, 0},
  {"floor-goal", BENCH_SLIDE, ELEM_ROWS, bench_chat, 0, 0},
  {"floor-markdown", BENCH_TAP, BENCH_DOCUMENT, bench_markdown_top, PRESENT_TEXT, 0},
  {"floor-markdown-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_markdown, PRESENT_TEXT, 0},
  {"floor-markdown-done", BENCH_TAP, ELEM_CLOSE_TEXT, bench_chat, 0, 0},
  {"floor-markdown-warm", BENCH_TAP, BENCH_DOCUMENT, bench_markdown_top, PRESENT_TEXT, 0},
  {"floor-markdown-warm-done", BENCH_TAP, ELEM_CLOSE_TEXT, bench_chat, 0, 0},
  {"floor-chat-scroll", BENCH_DRAG, BENCH_SWIPE_DOWN, bench_chat, 0, 0},
  {"floor-agents", BENCH_TAP, ELEM_AGENTS, bench_agents, PRESENT_AGENTS, 0},
  {"floor-agents-done", BENCH_TAP, ELEM_MENU_CLOSE, bench_chat, 0, 0},
  {"floor-back-to-goals", BENCH_SLIDE, ELEM_BACK, bench_goals, 0, 0},
  {"floor-goals-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_goals, 0, 0},
  {"floor-scope", BENCH_TAP, ELEM_SCOPE, bench_scope, PRESENT_MENU, 0},
  {"floor-pi-sessions", BENCH_TAP, ELEM_SCOPE_OPTION+RF_SCOPE_PI, bench_sessions, 0, 0},
  {"floor-pi-session", BENCH_SLIDE, ELEM_ROWS, bench_pi, 0, 0},
  {"floor-back-to-sessions", BENCH_SLIDE, ELEM_BACK, bench_sessions, 0, 0},
  {"floor-sessions-scroll", BENCH_DRAG, BENCH_SWIPE_UP, bench_sessions, 0, 0},
  {"floor-home", BENCH_ROOM, ELEM_BACK, bench_home, 0, 0}
};

/* State 0: not ready, 1: intended content shown, 2: shown and settled. */
typedef struct {
  Uint64 elapsed, update, draw, present;
  int slide, pos, state;
  unsigned sql, bakes, action;
} BenchFrame;

static struct {
  enum { PAUSE, PRESSED, ACTIVE, FINISHED } state;
  Uint32 due, start_ms;
  Uint64 started, tick, hz, clock_ns;
  unsigned action, n;
  int x, y, travel, origin, delayed;
  BenchFrame frames[4096];
} rec_bench;

static int bench_seed(App *app, const char *path)
{
  if (!rf_noc_outbox_init(&app->store) || !bench_rec_seed(app) || !bench_floor_seed(&app->store)) return 0;
  app->networked=1;
  app->loader=loader_open(path);
  if (!app->loader) return 0;
  rec_bench.hz=SDL_GetPerformanceFrequency();
  Uint64 start=SDL_GetPerformanceCounter();
  for (int i=0; i<10000; ++i) (void)SDL_GetPerformanceCounter();
  rec_bench.clock_ns=(SDL_GetPerformanceCounter()-start)*100000/rec_bench.hz;
  rec_bench.due=SDL_GetTicks()+RF_FACTORY_ACTIVE_MS+500;
  return 1;
}

static int bench_phases(const BenchStep *s)
{ return s->kind==BENCH_ROOM || s->kind==BENCH_SLIDE ? rf_motion_slide_phases(s->kind==BENCH_ROOM) : 0; }

static void bench_flush(App *app)
{
  SDL_RendererInfo info={0};
  SDL_GetRendererInfo(app->renderer,&info);
  boot("perf: begin %llu %s %d %d %d %d %llu v2 %d %d %d %d %d\n", (unsigned long long)rec_bench.hz,
       info.name,!!(info.flags & SDL_RENDERER_PRESENTVSYNC),app->width,app->height,
       BENCH_EPISODES,(unsigned long long)rec_bench.clock_ns,BENCH_GOALS,
       BENCH_GOALS+BENCH_PI_SESSIONS+1,BENCH_MESSAGES,BENCH_PLAYLISTS,BENCH_VIDEOS);
  for (unsigned i=0; i<rec_bench.n; ++i) {
    const BenchFrame *f=&rec_bench.frames[i];
    unsigned j=f->action;
    if (!i || rec_bench.frames[i-1].action!=j) {
      const BenchStep *s=journey+j;
      const char *kind=s->kind==BENCH_TAP ? "tap" : s->kind==BENCH_DRAG ? "drag" : "slide";
      boot("perf: action %s %d %d %s\n",s->name,bench_phases(s),s->delay_ms,kind);
    }
    boot("perf: frame %llu %llu %llu %llu %d %d %u %u %d\n",
         (unsigned long long)f->elapsed,(unsigned long long)f->update,
         (unsigned long long)f->draw,(unsigned long long)f->present,
         f->slide,f->pos,f->sql,f->bakes,f->state);
  }
}

static void bench_complete(void)
{
  rec_bench.state=FINISHED;
#ifdef __IPHONEOS__
  (void)SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED,"0");
#endif
}

static void bench_error(App *app, const char *reason)
{
  if (rec_bench.n) bench_flush(app);
  const Pane *p=app->pane;
  boot("perf: error step=%u action=%s %s (screen=%d module=%d workspace=%d layer=%d rows=%ld)\n",
       rec_bench.action,journey[rec_bench.action].name,reason,p->screen,p->module,p->workspace,pane_layer(p),p->count);
  bench_complete();
}

static int bench_position(const App *app, const BenchStep *s)
{ return s->layer==PRESENT_TEXT ? app->pane->reader.scroll : (int)app->pane->lv.pos; }

static int bench_press_point(App *app, const BenchStep *s)
{
  SDL_Rect box;
  if (s->kind==BENCH_DRAG) {
    if (pane_layer(app->pane)!=s->layer) return 0;
    int top=s->layer==PRESENT_TEXT ? READER_TOP : list_top(app);
    int bottom=s->layer==PRESENT_TEXT ? reader_height(app) : footer_top(app);
    rec_bench.x=app->width/2;
    rec_bench.y=s->target==BENCH_SWIPE_UP ? bottom-30 : top+30;
    rec_bench.travel=s->target*(bottom-top-60);
    return bottom-top>60;
  }
  if (s->target==BENCH_DOCUMENT) {
    if (!bench_markdown_point(app,&box)) return 0;
  } else if (!box_for(app,s->target,&box)) return 0;
  rec_bench.x=box.x+box.w/2;
  rec_bench.y=box.y+box.h/2;
  return s->target==BENCH_DOCUMENT || hit(app,rec_bench.x,rec_bench.y)==s->target;
}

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
  rec_bench.tick=SDL_GetPerformanceCounter();
  const BenchStep *s=journey+rec_bench.action;
  int drag=s->kind==BENCH_DRAG;
  if (rec_bench.state==ACTIVE && now-rec_bench.start_ms>10000) {
    bench_error(app,"timed out before expected content was presented and settled"); return;
  }
  if (!SDL_TICKS_PASSED(now,rec_bench.due)) return;
  if (rec_bench.state==PAUSE) {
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
    route_pointer(app,drag ? 0 : 2,rec_bench.x,rec_bench.y,0);
    if (s->delay_ms && !drag) SDL_Delay(s->delay_ms);
  } else if (drag && app->captured) {
    unsigned ms=SDL_min(now-rec_bench.start_ms,400u);
    if (s->delay_ms && !rec_bench.delayed && ms>=100) {
      rec_bench.delayed=1;
      SDL_Delay(s->delay_ms);
    }
    int y=rec_bench.y-(int)ms*rec_bench.travel/400;
    route_pointer(app,1,rec_bench.x,y,0);
    if (ms==400) route_pointer(app,2,rec_bench.x,y,0);
  }
  if (drag && app->captured) {
    unsigned motion=(now-rec_bench.start_ms)*60/1000+1;
    rec_bench.due=rec_bench.start_ms+(motion*1000+59)/60;
  } else {
    /* Only wake the scheduler to check the deadline; never force a present.
     * A delayed tap or loader event still follows the normal app path. */
    rec_bench.due=rec_bench.start_ms+10001;
  }
}

static int bench_onscreen(App *app, const BenchStep *s)
{
  const Pane *p=app->pane;
  return !app_layer(app) && pane_layer(p)==s->layer &&
    (!app->slide || app->slide<bench_phases(s));
}

static void bench_present(App *app, Uint64 drawing, Uint64 ready)
{
  if (rec_bench.state!=ACTIVE) return;
  Uint64 done=SDL_GetPerformanceCounter();
  if (rec_bench.n==SDL_arraysize(rec_bench.frames)) { bench_error(app,"frame buffer overflow"); return; }
  if (SDL_GetTicks()-rec_bench.start_ms>10000) { bench_error(app,"action exceeded deadline"); return; }
  const Pane *p=app->pane;
  const BenchStep *s=journey+rec_bench.action;
  int pos=bench_position(app,s);
  int content=bench_onscreen(app,s) && s->content(app);
  int settled=content && !app->slide && !p->presentation.moving && !app->captured && !p->lv.fling;
  rec_bench.frames[rec_bench.n++]=(BenchFrame){done-rec_bench.started,drawing-rec_bench.tick,
    ready-drawing,done-ready,app->slide,pos,settled ? 2 : content,ui_sql,app->ui.misses,rec_bench.action};
  ui_sql=0;
  if (!settled) return;
  if (s->kind==BENCH_DRAG && abs(pos-rec_bench.origin)<24) { bench_error(app,"drag did not advance content"); return; }
  if (++rec_bench.action==SDL_arraysize(journey)) {
    bench_flush(app);
    boot("perf: end %u %u\n",rec_bench.action,rec_bench.n);
    bench_complete();
  } else {
    rec_bench.state=PAUSE;
    rec_bench.due=SDL_GetTicks()+700;
  }
}
