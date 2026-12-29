/* Test-only companion to the native render loop. Use the real touch router,
 * motion clock, list loader and renderer. Never load a profile or start sync. */
enum { BENCH_ROOM = -1, BENCH_BACK = -2, BENCH_DRAG = -3, BENCH_EPISODES = 6144 };
static const struct {
  const char *name;
  int target, destination, delay_ms;
} journey[] = {
  {"rec", BENCH_ROOM, REC_MEDIA, 0},
  {"podcasts", 1, REC_SOURCES, 0},
  {"up-next", 0, REC_ITEMS, 0},
  {"notes", 0, REC_READER, 0},
  {"back-to-episodes", BENCH_BACK, REC_ITEMS, 0},
  {"scroll", BENCH_DRAG, REC_ITEMS, 0},
  {"control-scroll", BENCH_DRAG, REC_ITEMS, 100},
  {"back-to-podcasts", BENCH_BACK, REC_SOURCES, 0},
  {"back-to-rec", BENCH_BACK, REC_MEDIA, 0},
  {"podcasts-warm", 1, REC_SOURCES, 0},
  /* Compare with back-to-rec: a blocked UI thread must miss the entire slide. */
  {"control-back", BENCH_BACK, REC_MEDIA, 220}
};

typedef struct {
  Uint64 elapsed, update, draw, present;
  int slide, pos;
  unsigned sql, bakes, action;
} BenchFrame;

static struct {
  enum { PAUSE, PRESSED, ACTIVE, FINISHED } state;
  Uint32 due, start_ms;
  Uint64 started, tick, hz, clock_ns;
  unsigned action, n;
  int x, y, delayed;
  BenchFrame frames[2048];
} rec_bench;

/* Seed the same committed projection as a synced cache. This binary has its
 * own sandbox; repeats populate the same keys and never require credentials. */
static int bench_seed(App *app, const char *path)
{
  if (!rf_noc_outbox_init(&app->store)) return 0;
  char *sql = sqlite3_mprintf(
    "BEGIN;INSERT OR REPLACE INTO rec_pod_state VALUES(0,'configured',1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<64) "
    "INSERT OR REPLACE INTO rec_shows SELECT 0,printf('%%064x',i),printf('Station %%02d',i),1,1 FROM n;"
    "INSERT OR REPLACE INTO rec_sources SELECT 0,id,title,0,0,0 FROM rec_shows WHERE stage=0;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT OR REPLACE INTO rec_items SELECT 0,printf('%%064x',1000+i),printf('%%064x',1+i%%64),"
    "1700000000000+i*60000,printf('Synthetic episode %%04d: Test broadcast',i),"
    "'Fixture','','','full','notes',0 FROM n;"
    "INSERT OR REPLACE INTO rec_bodies VALUES('notes','# Synthetic broadcast notes',27);"
    "INSERT OR REPLACE INTO rec_podcasts(stage,id,ref,eligible,duration) "
    "SELECT 0,id,id,1,1800000 FROM rec_items WHERE stage=0;COMMIT;", BENCH_EPISODES);
  int ok = sql && sqlite3_exec(app->store.db, sql, NULL, NULL, NULL) == SQLITE_OK;
  sqlite3_free(sql);
  if (!ok) return 0;
  app->networked = 1;
  if (strcmp(path, ":memory:")) {
    app->loader = loader_open(path);
    if (!app->loader) return 0;
  }
  rec_bench.hz = SDL_GetPerformanceFrequency();
  Uint64 start = SDL_GetPerformanceCounter();
  for (int i = 0; i < 10000; ++i) (void)SDL_GetPerformanceCounter();
  rec_bench.clock_ns = (SDL_GetPerformanceCounter()-start)*100000 / rec_bench.hz;
  rec_bench.due = SDL_GetTicks() + RF_FACTORY_ACTIVE_MS + 500;
  return 1;
}

static int bench_destination(const Pane *p)
{
  if (p->module != RF_REC || (int)p->workspace != journey[rec_bench.action].destination) return 0;
  switch (p->workspace) {
    case REC_MEDIA: return p->media_route == LINK_REC && p->count > 1;
    case REC_SOURCES: return p->rec.podcast && p->rec.n && !strcmp(p->rec.rows[0].id, "up-next");
    case REC_ITEMS: return p->rec.podcast && !strcmp(p->thread, "up-next") &&
      p->count == BENCH_EPISODES && p->rec.n > 0;
    case REC_READER: return p->rec.podcast && p->rec.loaded;
    default: return 0;
  }
}

static void bench_flush(App *app)
{
  SDL_RendererInfo info = {0};
  SDL_GetRendererInfo(app->renderer, &info);
  boot("perf: begin %llu %s %d %d %d %d %llu\n", (unsigned long long)rec_bench.hz,
       info.name, !!(info.flags & SDL_RENDERER_PRESENTVSYNC), app->width, app->height,
       BENCH_EPISODES, (unsigned long long)rec_bench.clock_ns);
  for (unsigned i = 0; i < rec_bench.n; ++i) {
    BenchFrame *f = &rec_bench.frames[i];
    unsigned j = f->action;
    if (!i || rec_bench.frames[i-1].action != j) {
      int target = journey[j].target;
      boot("perf: action %s %d %d\n", journey[j].name,
           target == BENCH_DRAG ? 0 : rf_motion_slide_phases(target == BENCH_ROOM), journey[j].delay_ms);
    }
    boot("perf: frame %llu %llu %llu %llu %d %d %u %u\n",
         (unsigned long long)f->elapsed, (unsigned long long)f->update,
         (unsigned long long)f->draw, (unsigned long long)f->present,
         f->slide, f->pos, f->sql, f->bakes);
  }
  boot("perf: end %u %u\n", rec_bench.action, rec_bench.n);
}

static void bench_error(const char *reason)
{
  boot("perf: error step=%u %s\n", rec_bench.action, reason);
  rec_bench.state = FINISHED;
}

/* Taps start at release, not the preceding press highlight. Drive a fixed
 * trajectory by wall time, coalescing moves rather than replaying a backlog. */
static void bench_tick(App *app, Uint32 now)
{
  if (rec_bench.state == FINISHED) return;
  if (app->background || app->multi || app->width >= app->height) {
    bench_error("not foreground portrait"); return;
  }
  rec_bench.tick = SDL_GetPerformanceCounter();
  int target = journey[rec_bench.action].target;
  int delay = journey[rec_bench.action].delay_ms;
  if (rec_bench.state == ACTIVE && now-rec_bench.start_ms > 10000) {
    bench_error("action timeout"); return;
  }
  if (!SDL_TICKS_PASSED(now, rec_bench.due)) return;
  if (rec_bench.state == PAUSE) {
    int x = app->width/2, y = list_top(app) + RF_CELL_HEIGHT/2;
    if (target == BENCH_ROOM) {
      SDL_Rect box = card_box(app, RF_ROOM_REC);
      y = box.y + box.h/2;
    } else if (target == BENCH_BACK) { x = 20; y = NAV_BAR_H/2; }
    else if (target == BENCH_DRAG) y = footer_top(app)-30;
    else y += target * RF_CELL_HEIGHT;
    rec_bench.x = x; rec_bench.y = y;
    if (target != BENCH_DRAG) {
      route_pointer(app, 0, x, y, 0);
      rec_bench.state = PRESSED;
      rec_bench.due = now + 65;
      return;
    }
  }
  if (rec_bench.state != ACTIVE) {
    rec_bench.state = ACTIVE;
    rec_bench.started = rec_bench.tick;
    rec_bench.start_ms = now;
    rec_bench.delayed = 0;
    ui_sql = 0;
    route_pointer(app, target == BENCH_DRAG ? 0 : 2, rec_bench.x, rec_bench.y, 0);
    if (delay && target != BENCH_DRAG) SDL_Delay(delay);
  } else if (target == BENCH_DRAG && app->captured) {
    unsigned ms = SDL_min(now-rec_bench.start_ms, 400u);
    if (delay && !rec_bench.delayed && ms >= 100) {
      rec_bench.delayed = 1;
      SDL_Delay(delay);
    }
    int y = rec_bench.y - (int)ms * (rec_bench.y-list_top(app)-30) / 400;
    route_pointer(app, 1, rec_bench.x, y, 0);
    if (ms == 400) route_pointer(app, 2, rec_bench.x, y, 0);
  }
  if (target == BENCH_DRAG && app->captured) {
    unsigned motion = (now-rec_bench.start_ms)*60/1000 + 1;
    rec_bench.due = rec_bench.start_ms + (motion*1000+59)/60;
  } else rec_bench.due = now + 250;
}

static void bench_present(App *app, Uint64 drawing, Uint64 ready)
{
  if (rec_bench.state != ACTIVE) return;
  Uint64 done = SDL_GetPerformanceCounter();
  if (rec_bench.n == SDL_arraysize(rec_bench.frames)) { bench_error("overflow"); return; }
  Pane *p = app->pane;
  rec_bench.frames[rec_bench.n++] = (BenchFrame){done-rec_bench.started, drawing-rec_bench.tick,
    ready-drawing, done-ready, app->slide, (int)p->lv.pos, ui_sql, app->ui.misses, rec_bench.action};
  ui_sql = 0;
  if (app->slide || app->captured || p->lv.fling) return;
  if (!bench_destination(p)) { bench_error("wrong screen or missing content"); return; }
  if (++rec_bench.action == SDL_arraysize(journey)) {
    rec_bench.state = FINISHED;
    bench_flush(app);
  } else {
    rec_bench.state = PAUSE;
    rec_bench.due = SDL_GetTicks() + 700;
  }
}
