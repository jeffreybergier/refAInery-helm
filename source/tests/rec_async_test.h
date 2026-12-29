/* Synthetic on-disk WAL only. The worker's SQLite hooks are installed before
 * any request; all barrier state is worker-owned or read after handoff/join. */
#define ASYNC_SLOT_SQL "SELECT i.id,CASE WHEN"
#define ASYNC_PAGE_SQL "SELECT i.id,b.title"
#define ASYNC_COUNT_SQL "SELECT sum(i.n) FROM rec_list_totals"
#define ASYNC_VERSION_SQL "SELECT coalesce((SELECT cursor FROM cursors"
#include "bench_list_viewport.h"

typedef struct {
  SDL_sem *entered,*release;
  const char *pause_sql;
  int pause_begin;
  int slots,pages,counts;
} RecReadBarrier;

typedef struct {
  App *app;
  RFStore writer;
  char path[64];
  RecReadBarrier barrier;
} RecAsyncFixture;

static void async_sql(RFStore *store,const char *sql)
{
  int rc=sqlite3_exec(store->db,sql,NULL,NULL,NULL);
  if (rc!=SQLITE_OK) fprintf(stderr,"%s\n%s\n",sql,sqlite3_errmsg(store->db));
  assert(rc==SQLITE_OK);
}

static void async_pause(RecReadBarrier *b)
{
  assert(SDL_SemPost(b->entered)==0);
  assert(SDL_SemWaitTimeout(b->release,5000)==0);
}

static int async_authorize(void *context,int action,const char *arg,const char *column,
                           const char *database,const char *trigger)
{
  (void)column; (void)database; (void)trigger;
  RecReadBarrier *b=context;
  if (b->pause_begin && action==SQLITE_TRANSACTION && !strcmp(arg,"BEGIN")) {
    b->pause_begin=0;
    async_pause(b);
  }
  return SQLITE_OK;
}

static int async_trace(unsigned event,void *context,void *statement,void *unused)
{
  (void)unused;
  RecReadBarrier *b=context;
  const char *sql=sqlite3_sql(statement);
  if (!sql) return 0;
  if (event==SQLITE_TRACE_ROW && strstr(sql,ASYNC_SLOT_SQL)) ++b->slots;
  if (event==SQLITE_TRACE_STMT && strstr(sql,ASYNC_PAGE_SQL)) ++b->pages;
  if (event==SQLITE_TRACE_STMT && strstr(sql,ASYNC_COUNT_SQL)) ++b->counts;
  /* When the token returns its row, SQLite has pinned the WAL snapshot.
   * For cancellation tests this can also stop inside the playlist VM. */
  if (event==SQLITE_TRACE_ROW && b->pause_sql && strstr(sql,b->pause_sql)) {
    b->pause_sql=NULL;
    async_pause(b);
  }
  return 0;
}

static void async_fixture_open(RecAsyncFixture *f,int episodes)
{
  strcpy(f->path,"build/rec-async-XXXXXX");
  int fd=mkstemp(f->path);
  assert(fd>=0 && !close(fd));
  App *a=f->app=calloc(1,sizeof *a);
  assert(a && rf_store_open(&a->store,f->path)==SQLITE_OK && rf_noc_outbox_init(&a->store));
  assert(rf_store_open(&f->writer,f->path)==SQLITE_OK);
  assert(rec_scalar(&a->store,"SELECT journal_mode='wal' FROM pragma_journal_mode","")==1);
  char sql[768];
  sqlite3_snprintf(sizeof sql,sql,"INSERT INTO rec_sources VALUES(0,'show','Show',0,0,0),(0,'news','News',1,0,0);"
    "INSERT INTO rec_shows VALUES(0,'show','Show',1,1);"
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) VALUES(0,'" ITEM "','news',1,'News item',0);"
    "CREATE TABLE unrelated(n);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) SELECT 0,printf('%%064x',i),'show',10,'Episode',0 FROM n;",episodes);
  async_sql(&a->store,sql);
  assert(rf_store_cursor_set(&a->store,RF_REC,"00000000-0000-0000-0000-000000000001:1")==SQLITE_OK);
  RFListLoader *l=a->loader=loader_open(f->path);
  assert(l);
  f->barrier.entered=SDL_CreateSemaphore(0); f->barrier.release=SDL_CreateSemaphore(0);
  assert(f->barrier.entered && f->barrier.release);
  assert(!sqlite3_set_authorizer(l->store.db,async_authorize,&f->barrier));
  assert(!sqlite3_trace_v2(l->store.db,SQLITE_TRACE_STMT|SQLITE_TRACE_ROW,async_trace,&f->barrier));
  Pane *p=a->pane=&a->panes[a->leaf=LIST];
  p->screen=LIST; p->module=RF_REC; p->workspace=REC_ITEMS;
  p->rec.podcast=p->rec.valid=1;
  p->count=episodes;
  p->generation=++a->next_generation;
  strcpy(p->thread,"up-next");
}

static void async_fixture_close(RecAsyncFixture *f)
{
  loader_close(f->app->loader);
  SDL_DestroySemaphore(f->barrier.entered);
  SDL_DestroySemaphore(f->barrier.release);
  rf_store_close(&f->writer);
  rf_store_close(&f->app->store);
  assert(!unlink(f->path));
  free(f->app);
}

static void async_window(App *app,int first)
{
  assert(rec_snapshot_read(&app->store,&app->pane->rec.snapshot));
  rec_window(&app->store,&app->pane->rec,app->pane->thread,first,WIN_ROWS);
  assert(app->pane->rec.n==WIN_ROWS);
}

static void async_wait_ready(RFListLoader *l,int playlist)
{
  for (int i=0;i<500;++i) {
    SDL_LockMutex(l->lock);
    int ready=l->state==PAGE_READY;
#ifdef RF_HELM_MEDIA
    if (playlist) ready=l->podcast.state==POD_LOAD_READY;
#else
    (void)playlist;
#endif
    SDL_UnlockMutex(l->lock);
    if (ready) return;
    SDL_Delay(10);
  }
  assert(!"REC worker did not report ready");
}

typedef struct { int statements,steps; } RecUIWork;

static int trace_rec_ui(unsigned event,void *context,void *statement,void *unused)
{
  (void)event; (void)unused;
  RecUIWork *work=context;
  ++work->statements;
  work->steps+=sqlite3_stmt_status(statement,SQLITE_STMTSTATUS_VM_STEP,0);
  return 0;
}

static void check_rec_prefetch_after_commit(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,50000);
  App *a=f.app;
  Pane *p=a->pane;
  async_window(a,10000);
  /* Equal-date records exercise both inclusive keyset directions. */
  const RFRange scroll[]={{10056,10063},{10036,10043}};
  for (size_t i=0;i<SDL_arraysize(scroll);++i) {
    assert(prefetch_page(a,scroll[i],2)==1);
    async_wait_ready(a->loader,0);
    async_sql(&f.writer,"INSERT INTO unrelated VALUES(1);"
      "INSERT OR REPLACE INTO rec_pending VALUES('" ITEM "','news-mark',1,NULL);"
      "INSERT OR REPLACE INTO rec_items(stage,id,source,stamp,title,read) VALUES(1,'staged','show',1,'Staged',0)");
    /* This commit really invalidates News, not Podcast. */
    RFRecSnapshot latest;
    assert(rec_snapshot_read(&a->store,&latest));
    assert(!rec_same_page(&p->rec.snapshot,&latest,0,"unread"));
    /* A live uncommitted writer does not block the UI's WAL validation. */
    async_sql(&f.writer,"BEGIN IMMEDIATE; UPDATE rec_pending SET desired=0 WHERE op='news-mark';");
    RecUIWork work={0};
    assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
    assert(prefetch_page(a,scroll[i],2)==1);
    assert(work.statements==1 && work.steps<128); /* No rank/count/page on the UI. */
    printf("REC READY validation: %d statement, %d VM steps under WAL writer\n",work.statements,work.steps);
    for (int j=0;j<8;++j) assert(prefetch_page(a,scroll[i],2)==1);
    assert(work.statements==1);
    /* Even a coarse sync/outbox notification must not rerank this pane. */
    work=(RecUIWork){0};
    p->lv.pos=(double)scroll[i].first*RF_CELL_HEIGHT;
    unsigned generation=p->generation;
    rec_refresh_collection(a);
    assert(p->generation==generation && work.statements==3 && work.steps<160);
    assert(p->rec.pending); /* A coarse pending notice is not a page rebuild. */
    assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
    async_sql(&f.writer,"ROLLBACK");
    assert(p->rec.first==(int)scroll[i].first-WIN_OVER);
    RFRecRow expected;
    assert(rec_collection_fetch(&a->store,&expected,1,p->thread,(int)scroll[i].first,(RFRecSeek){0},1)==1);
    assert(!strcmp(expected.id,p->rec.rows[scroll[i].first-p->rec.first].id));
  }
  async_fixture_close(&f);
}

static void check_rec_first_visible_window(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  /* A model can have a count before layout exposes any rows. Later, the
   * first visible window must not read new rows with the old model's count. */
  assert(rec_snapshot_read(&a->store,&p->rec.snapshot));
  a->height=600; a->width=360;
  async_sql(&f.writer,"BEGIN IMMEDIATE; DELETE FROM rec_items WHERE source='show' AND id=printf('%064x',1);");
  assert(rf_store_cursor_set(&f.writer,RF_REC,"00000000-0000-0000-0000-000000000001:2")==SQLITE_OK);
  async_sql(&f.writer,"COMMIT");
  rec_prepare(a);
  assert(p->count==199 && p->rec.n>0);
  assert(!strcmp(p->rec.snapshot.cursor,"00000000-0000-0000-0000-000000000001:2"));
  async_fixture_close(&f);
}

static void check_rec_prefetch_snapshot(void)
{
  /* Relevant publication before the worker reads, during its pinned read,
   * and after READY are distinct races. Also cover a same-connection mark,
   * which a UI PRAGMA data_version would never report. */
  for (int race=0;race<4;++race) {
    RecAsyncFixture f={0};
    async_fixture_open(&f,200);
    App *a=f.app;
    RFListLoader *l=a->loader;
    f.barrier.pause_begin=race==0;
    f.barrier.pause_sql=race==1 ? ASYNC_VERSION_SQL : NULL;
    async_window(a,0);
    RFRange range={56,63};
    assert(prefetch_page(a,range,2)==1);
    if (race<2) assert(SDL_SemWaitTimeout(f.barrier.entered,5000)==0);
    else async_wait_ready(l,0);
    if (race==3) {
      char id[65];
      snprintf(id,sizeof id,"%064x",1);
      assert(rf_rec_queue(&a->store,id,1,NULL));
    } else {
      async_sql(&f.writer,"BEGIN IMMEDIATE; UPDATE rec_items SET title='Published';");
      /* A reset can republish the same wire cursor, e.g. a richer cache
       * projection after an upgrade. It is still a new local generation. */
      const char *cursor=race==1 ? "00000000-0000-0000-0000-000000000001:1" :
        "00000000-0000-0000-0000-000000000001:2";
      assert(rf_store_cursor_set(&f.writer,RF_REC,cursor)==SQLITE_OK);
      async_sql(&f.writer,"COMMIT");
    }
    if (race<2) {
      assert(SDL_SemPost(f.barrier.release)==0);
      async_wait_ready(l,0);
    }
    SDL_LockMutex(l->lock);
    if (race==0) assert(f.barrier.pages==0); /* Never use old keyset anchors on a new model. */
    else assert(f.barrier.pages==1 && !strcmp(l->rows.items[0].title,"Episode"));
    SDL_UnlockMutex(l->lock);
    assert(prefetch_page(a,range,2)==-1 && a->pane->rec.first==0);
    async_fixture_close(&f);
  }
}

/* A SELECT on an already pinned UI transaction cannot certify READY. */
static void check_rec_pinned_ui(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  async_window(a,0);
  RFRange range={56,63};
  assert(prefetch_page(a,range,2)==1);
  async_wait_ready(a->loader,0);
  async_sql(&a->store,"BEGIN");
  RFRecSnapshot pinned;
  assert(rec_snapshot_read(&a->store,&pinned));
  async_sql(&f.writer,"UPDATE cursors SET cursor=cursor WHERE module=3");
  assert(prefetch_page(a,range,2)==1 && p->rec.first==0);
  async_sql(&a->store,"ROLLBACK");
  async_fixture_close(&f);
}

static int pause_at_page_wake(void *context,SDL_Event *event)
{
  RecAsyncFixture *f=context;
  if (event->type==f->app->loader->wake) async_pause(&f->barrier);
  return 1;
}

static RFRange async_displayed_range(App *a)
{
  SDL_Rect row;
  assert(box_for(a,ELEM_ROWS,&row));
  /* Use the same presentation coordinates as row feedback and hit testing. */
  int pos=list_top(a)+4-row.y;
  return rf_visible(pos,list_height(a),pane_row_height(a->pane),total_rows(a));
}

static void check_async_rows(App *a,const char *title,int removed)
{
  Pane *p=a->pane;
  RFRange visible=async_displayed_range(a);
  assert(visible.first<visible.end && visible.first>=(size_t)p->rec.first &&
    visible.end<=(size_t)(p->rec.first+p->rec.n));
  for (size_t i=visible.first;i<visible.end;++i) {
    char expected[65];
    snprintf(expected,sizeof expected,"%064zx",i+1+removed);
    const RFRecRow *row=&p->rec.rows[i-p->rec.first];
    assert(!strcmp(row->id,expected) && !strcmp(row->title,title));
  }
}

static void check_async_coverage(App *a,const char *title)
{
  check_async_rows(a,title,0);
}

/* READY built before motion, during an active writer, or published while the
 * worker is paused can all extend the same old viewport model. */
static void check_rec_published_in_motion(void)
{
  for (int race=2;race>=0;--race) {
    RecAsyncFixture f={0};
    async_fixture_open(&f,200);
    App *a=f.app;
    Pane *p=a->pane;
    a->height=600; a->width=360; a->networked=1;
    async_window(a,0);
    RFRange range={56,63};
    assert(sqlite3_busy_timeout(f.writer.db,0)==SQLITE_OK);
    if (race) p->lv.bar=1;
    if (race==1) async_sql(&f.writer,"BEGIN IMMEDIATE");
    if (race==2) SDL_AddEventWatch(pause_at_page_wake,&f);
    assert(prefetch_page(a,range,2)==1);
    if (race==2) assert(SDL_SemWaitTimeout(f.barrier.entered,5000)==0);
    else async_wait_ready(a->loader,0);
    /* The paused worker cannot run cleanup before this attempt. */
    if (race!=1) assert(rf_store_begin(&f.writer)==SQLITE_OK);
    async_sql(&f.writer,"UPDATE rec_items SET title='After READY' WHERE source='show';"
      "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
    assert(sqlite3_db_readonly(a->loader->store.db,"main")==1);
    /* The mailbox retains prepared rows, not any read transaction. */
    int log=-1,checkpointed=-1;
    assert(sqlite3_wal_checkpoint_v2(f.writer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,&log,&checkpointed)==SQLITE_OK);
    assert(log==0 && checkpointed==0);
    if (race==2) {
      assert(SDL_SemPost(f.barrier.release)==0);
      SDL_DelEventWatch(pause_at_page_wake,&f);
    }
    RecUIWork work={0};
    assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
    p->lv.bar=1;
    p->lv.pos=(double)(range.first+1)*RF_CELL_HEIGHT;
    rec_prepare(a);
    assert(work.statements==0 && p->rec.first==56-WIN_OVER);
    check_async_coverage(a,"Episode");
    p->lv.bar=0;
    /* The first resting preparation must rebuild even though READY was
     * already consumed and no NOC revision was posted. */
    rec_prepare(a);
    assert(p->rec.first>0);
    check_async_coverage(a,"After READY");
    assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
    async_fixture_close(&f);
  }
}

static void check_rec_motion_without_ready(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,0);
  p->lv.bar=1;
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  rec_prepare(a);
  async_sql(&f.writer,"BEGIN; UPDATE rec_items SET title='At rest' WHERE source='show';"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT;");
  rec_prepare(a);
  assert(work.statements==0);
  check_async_coverage(a,"Episode");
  p->lv.bar=0;
  rec_prepare(a);
  check_async_coverage(a,"At rest");
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  async_fixture_close(&f);
}

static void check_rec_deep_probe(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,0);
  a->pane->lv.pos=144*RF_CELL_HEIGHT;
  SDL_Rect row;
  assert(box_for(a,ELEM_ROWS,&row));
  int shown=list_top(a)+4-row.y;
  BenchViewport sample=deep_list_rows(a);
  assert(sample.first==shown/RF_CELL_HEIGHT);
  assert(sample.end==(shown+list_height(a)+RF_CELL_HEIGHT-1)/RF_CELL_HEIGHT);
  assert(sample.missing); /* The painted rows exist, but not at the requested position. */
  a->pane->lv.pos=0;
  sample=deep_list_rows(a);
  assert(sample.first==0 && !sample.missing);
  async_fixture_close(&f);
}

static void check_rec_fallback_motion(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,0);
  loader_close(a->loader);
  a->loader=NULL;
  p->lv.bar=1;
  async_sql(&f.writer,"BEGIN; DELETE FROM rec_items WHERE id=printf('%064x',1);"
    "UPDATE rec_items SET title='Committed' WHERE source='show';"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT;");
  assert(sqlite3_busy_timeout(f.writer.db,0)==SQLITE_OK);
  async_sql(&f.writer,"BEGIN IMMEDIATE; UPDATE rec_items SET title='Uncommitted' WHERE source='show'");
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  rec_prepare(a);
  assert(work.statements==0 && p->count==200);
  check_async_coverage(a,"Episode");
  p->lv.pos=144*RF_CELL_HEIGHT;
  rec_prepare(a);
  printf("REC no loader while moving: SQL=%d desired=%.0f presented=%.0f count=%ld\n",
    work.statements,p->lv.pos,list_display_pos(a),p->count);
  fflush(stdout);
  assert(list_display_pos(a)==144*RF_CELL_HEIGHT && p->count==199 && work.statements>0);
  check_async_rows(a,"Committed",1);
  /* A commit after the last input still needs checking when motion stops. */
  async_sql(&f.writer,"UPDATE rec_items SET title='Settled' WHERE source='show';"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  assert(sqlite3_wal_checkpoint_v2(f.writer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,NULL,NULL)==SQLITE_OK);
  p->lv.bar=0;
  rec_prepare(a);
  check_async_rows(a,"Settled",1);
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  async_fixture_close(&f);
}

static void check_rec_settle_after_shrink(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,100);
  p->lv.pos=110*RF_CELL_HEIGHT;
  p->lv.bar=1;
  async_sql(&f.writer,"BEGIN; DELETE FROM rec_items WHERE source='show' AND id>printf('%064x',30);"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  rec_prepare(a);
  assert(p->count==200);
  check_async_coverage(a,"Episode");
  p->lv.bar=0;
  rec_prepare(a);
  assert(p->count==30);
  /* A refreshed count invalidates the old scroll extent as well as the
   * window. The renderer uses the position, not just the clamped row range. */
  assert(list_display_pos(a)==30*RF_CELL_HEIGHT-list_height(a));
  check_async_coverage(a,"Episode");
  async_fixture_close(&f);
}

/* The entire replacement must use one committed snapshot, even if a writer
 * commits across its count/fetch. READY must not keep a reader pinned. */
static void check_rec_rebuild_snapshot(int reversed)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,0);
  p->lv.bar=1;
  p->lv.pos=144*RF_CELL_HEIGHT;
  async_sql(&f.writer,"BEGIN; DELETE FROM rec_items WHERE source='show' AND id>printf('%064x',30);"
    "UPDATE rec_items SET title='Thirty' WHERE source='show'; UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  rec_prepare(a);
  async_wait_ready(a->loader,0);
  f.barrier.pause_sql=ASYNC_VERSION_SQL;
  rec_prepare(a);
  assert(SDL_SemWaitTimeout(f.barrier.entered,5000)==0);
  assert(p->count==200 && work.statements==0);
  check_async_coverage(a,"Episode");

  assert(sqlite3_busy_timeout(f.writer.db,0)==SQLITE_OK);
  async_sql(&f.writer,"BEGIN IMMEDIATE; DELETE FROM rec_items WHERE source='show' AND id>printf('%064x',10);"
    "UPDATE rec_items SET title='Ten' WHERE source='show'; UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  assert(SDL_SemPost(f.barrier.release)==0);
  async_wait_ready(a->loader,0);
  assert(sqlite3_wal_checkpoint_v2(f.writer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,NULL,NULL)==SQLITE_OK);
  if (reversed) p->lv.pos=0; /* This viewport is still covered by the old page. */
  rec_prepare(a);
  if (reversed) {
    assert(p->count==200 && list_display_pos(a)==0);
    check_async_coverage(a,"Episode");
  } else {
    assert(p->count==30 && list_display_pos(a)==30*RF_CELL_HEIGHT-list_height(a));
    check_async_coverage(a,"Thirty");
    rec_activate(a,ELEM_ROWS+29);
    assert(a->leaf==LIST);
  }
  assert(work.statements==0);
  p->lv.bar=0;
  if (!reversed) {
    rec_activate(a,ELEM_ROWS+29); /* The painted item was deleted after the read. */
    assert(a->leaf==LIST);
  }
  rec_prepare(a);
  assert(p->count==10 && list_display_pos(a)==(reversed ? 0 : 10*RF_CELL_HEIGHT-list_height(a)));
  check_async_coverage(a,"Ten");
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  async_fixture_close(&f);
}

static void check_wheel_rows(App *a,sqlite3_int64 published,int updates)
{
  const Pane *p=a->pane;
  const char *const titles[]={"Episode","Update A","Update B","Update C"};
  int removed=(int)(p->rec.snapshot.published-published);
  assert(removed>=0 && removed<=updates && p->count==360-removed);
  check_async_rows(a,titles[removed],removed);
}

static void check_rec_wheel_bursts(void)
{
  for (int churn=0;churn<2;++churn) {
    RecAsyncFixture f={0};
    async_fixture_open(&f,360);
    App *a=f.app;
    Pane *p=a->pane;
    a->height=a->viewport_h=568;
    a->width=a->viewport_w=320;
    a->networked=1;
    a->theme=&rf_after_hours;
    a->window=SDL_CreateWindow("REC motion",0,0,a->width,a->height,SDL_WINDOW_HIDDEN);
    assert(a->window);
    a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
    assert(a->renderer);
    async_window(a,0);
    sqlite3_int64 published=p->rec.snapshot.published;
    RecUIWork work={0};
    assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
    assert(sqlite3_busy_timeout(f.writer.db,0)==SQLITE_OK);
    for (int direction=-1;direction<=1;direction+=2) {
      int origin=(int)list_display_pos(a), before=origin, blocked=0, streak=0, longest=0, clipped=0;
      int publishing=churn && direction>0;
      /* Commit on the other connection during both legs, and keep a writer
       * open across page reads. Relevant publications also change rank/count. */
      for (int step=0;step<86;++step) {
        if (step%10==0) {
          if (publishing && step<=20) {
            const char *title=step==0 ? "Update A" : step==10 ? "Update B" : "Update C";
            char sql[320];
            snprintf(sql,sizeof sql,"BEGIN IMMEDIATE; DELETE FROM rec_items WHERE id=printf('%%064x',%d);"
              "UPDATE rec_items SET title='%s' WHERE source='show';"
              "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT",1+step/10,title);
            async_sql(&f.writer,sql);
          }
          async_sql(&f.writer,"BEGIN IMMEDIATE; INSERT INTO unrelated VALUES(1)");
        }
        wheel_at(a,100,0,direction);
        rec_prepare(a);
        assert(render_frame(a,NULL)==0);
        clipped+=deep_list_rows(a).missing;
        check_wheel_rows(a,published,publishing ? 3 : 0);
        /* Allow any requested refill to finish. This measures continuity
         * after READY, not wall-clock presentation intervals. */
        int handed_off=0;
        for (int handoff=0;handoff<3;++handoff) {
          SDL_LockMutex(a->loader->lock);
          int pending=a->loader->state!=PAGE_IDLE;
          SDL_UnlockMutex(a->loader->lock);
          if (!pending) break;
          async_wait_ready(a->loader,0);
          rec_prepare(a);
          handed_off=1;
        }
        if (handed_off) {
          assert(render_frame(a,NULL)==0);
          check_wheel_rows(a,published,publishing ? 3 : 0);
        }
        assert(p->lv.bar);
        int presented=(int)list_display_pos(a);
        assert(hit(a,100,list_top(a))==ELEM_ROWS+presented/RF_CELL_HEIGHT);
        blocked+=deep_list_rows(a).missing;
        streak=presented!=(int)p->lv.pos && presented==before ? streak+1 : 0;
        longest=SDL_max(longest,streak);
        before=presented;
        if (step%10==9 || step==85) async_sql(&f.writer,"COMMIT");
      }
      SDL_LockMutex(a->loader->lock);
      assert(a->loader->state==PAGE_IDLE);
      int counts=f.barrier.counts;
      SDL_UnlockMutex(a->loader->lock);
      printf("REC wheel %s %s: 86/86 covered, requested=%.0f travel=%d px, "
        "clamped before/after READY=%d/%d, longest frozen=%d, UI SQL=%d, reader counts=%d\n",
        churn ? "publish" : "control",direction<0 ? "out" : "back",p->lv.pos,
        before-origin,clipped,blocked,longest,work.statements,counts);
      fflush(stdout);
      assert(work.statements==0);
      assert(before==(int)p->lv.pos && abs(before-origin)==86*48 && !blocked);
      assert(counts==publishing && (clipped>0)==publishing);
      if (direction>0) assert(p->rec.first==0 && p->count==(churn ? 357 : 360));
      assert(sqlite3_wal_checkpoint_v2(f.writer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,NULL,NULL)==SQLITE_OK);
    }
    p->lv.bar=0;
    rec_prepare(a);
    assert(p->rec.first==0);
    check_async_rows(a,churn ? "Update C" : "Episode",churn ? 3 : 0);
    assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
    rf_ui_purge(&a->ui);
    SDL_DestroyRenderer(a->renderer);
    SDL_DestroyWindow(a->window);
    async_fixture_close(&f);
  }
}

static void check_rec_superseded_motion(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  async_window(a,0);
  f.barrier.pause_begin=1;
  p->lv.bar=1;
  RFRange next={56,63};
  assert(prefetch_page(a,next,2)==1);
  assert(SDL_SemWaitTimeout(f.barrier.entered,5000)==0);
  p->generation=++a->next_generation; /* Replace the pane while its read runs. */
  assert(SDL_SemPost(f.barrier.release)==0);
  async_wait_ready(a->loader,0);
  assert(prefetch_page(a,next,2)==1 && p->rec.first==0);
  async_wait_ready(a->loader,0);
  assert(prefetch_page(a,next,2)==1 && p->rec.first==56-WIN_OVER);
  async_fixture_close(&f);
}

static void check_rec_stale_row_action(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->height=600; a->width=360; a->networked=1;
  async_window(a,0);
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  p->lv.bar=1;
  /* A painted row is not an authority to do work during the wheel burst. */
  rec_activate(a,ELEM_ROWS);
  assert(work.statements==0 && a->pane==p && a->leaf==LIST);
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  p->lv.bar=0;
  async_sql(&f.writer,"BEGIN; UPDATE rec_shows SET active=0,known=0 WHERE id='show';"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  rec_activate(a,ELEM_ROWS);
  assert(a->pane==p && a->leaf==LIST);
  rec_prepare(a);
  assert(p->count==0 && !p->rec.n);
  async_fixture_close(&f);
}

#ifdef RF_HELM_MEDIA
#include "../native/podcast_snapshot_schema.h"
#include "../native/media_host.h"

static void check_downloaded_snapshot(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,201);
  App *a=f.app;
  Pane *p=a->pane;
  p->count=200;
  /* Exercise the real file triggers; the cache worker suite also tests
   * installation and writes through pod_save. No device files are opened. */
  async_sql(&f.writer,
    "CREATE TABLE podcast_files(id TEXT PRIMARY KEY,ref TEXT,state TEXT,error TEXT,received INTEGER,verified TEXT);"
    "CREATE TABLE podcast_settings(allow_other,wifi,usage,available,persisted,error);"
    "CREATE TABLE podcast_ready_version(version INTEGER NOT NULL);"
    "INSERT INTO podcast_ready_version VALUES(42);"
    "INSERT INTO rec_podcasts(stage,id,ref) SELECT 0,id,id FROM rec_items WHERE source='show';"
    "INSERT INTO podcast_files SELECT id,ref,'ready','',0,'fixture' FROM rec_podcasts WHERE id<>printf('%064x',201);");
  RFRecSnapshot legacy;
  assert(rec_snapshot_read(&a->store,&legacy) && !legacy.downloaded);
  assert(rf_store_begin(&f.writer)==SQLITE_OK && pod_snapshot_schema(&f.writer) && rf_store_commit(&f.writer)==SQLITE_OK);
  assert(rec_scalar(&a->store,"SELECT count(*) FROM podcast_files WHERE state='ready'","")==200);
  assert(rec_scalar(&a->store,"SELECT count(*) FROM sqlite_master WHERE name='podcast_ready_version'","")==0);
  strcpy(p->thread,"downloaded");
  async_window(a,0);
  RFRange range={56,63};
  assert(prefetch_page(a,range,2)==1);
  async_wait_ready(a->loader,0);
  RFRecSnapshot before=p->rec.snapshot,after;
  async_sql(&f.writer,
    "INSERT INTO rec_sources VALUES(0,'unknown','Unknown',0,0,0);"
    "INSERT INTO rec_shows VALUES(0,'unknown','Unknown',0,0);"
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) VALUES(0,'hidden','unknown',0,'Hidden',0);"
    "INSERT INTO rec_podcasts(stage,id,ref) VALUES(0,'hidden','hidden-ref');"
    "INSERT INTO podcast_files VALUES('hidden','hidden-ref','ready','',0,'fixture');"
    "INSERT INTO podcast_files VALUES(printf('%064x',201),printf('%064x',201),'pending','',0,'');"
    "UPDATE podcast_files SET received=123");
  /* Neither a ready file for an unknown show nor a visible transfer that
   * isn't ready changes Downloaded. The latter changes other lists' labels. */
  assert(rec_collection_count(&a->store,p->thread,1)==200);
  assert(rec_snapshot_read(&a->store,&after));
  assert(rec_same_playlist(&before,&after,"downloaded"));
  assert(!rec_same_page(&before,&after,1,"all"));
  assert(prefetch_page(a,range,2)==1 && p->rec.first==56-WIN_OVER);

  RFRange reverse={36,43};
  assert(prefetch_page(a,reverse,2)==1);
  async_wait_ready(a->loader,0);
  RFPodLoadRequest request={.scope="downloaded"};
  snprintf(request.id,sizeof request.id,"%064x",1);
  podcast_request_load(a,request);
  async_wait_ready(a->loader,1);
  async_sql(&f.writer,"UPDATE podcast_files SET state='retired' WHERE id=printf('%064x',200);");
  assert(rec_collection_count(&a->store,p->thread,1)==199);
  assert(rec_snapshot_read(&a->store,&after));
  assert(!rec_same_playlist(&before,&after,"downloaded") && rec_same_playlist(&before,&after,"up-next"));
  assert(prefetch_page(a,reverse,2)==-1 && p->rec.first==56-WIN_OVER);
  p->lv.bar=1;
  RecUIWork motion={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&motion));
  podcast_publish_load(a);
  assert(motion.statements==0 && a->podcast_loading && !a->player.open);
  SDL_LockMutex(a->loader->lock);
  assert(a->loader->podcast.state==POD_LOAD_READY && a->loader->podcast.value.count==200);
  SDL_UnlockMutex(a->loader->lock);
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  p->lv.bar=0;
  podcast_publish_load(a);
  assert(a->podcast_loading); /* Refresh before handing any list to playback. */
  async_wait_ready(a->loader,1);
  SDL_LockMutex(a->loader->lock);
  const RFPodLoadResult *result=&a->loader->podcast.value;
  assert(result->status==RF_MEDIA_OK && result->count==199 && result->start==0);
  SDL_UnlockMutex(a->loader->lock);
  a->sync.rec.state=RF_UNAUTHORIZED;
  podcast_publish_load(a);
  assert(!a->podcast_loading && !a->player.open);
  async_fixture_close(&f);
}

static void check_rec_play_action(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,200);
  App *a=f.app;
  Pane *p=a->pane;
  a->networked=1;
  a->sync.rec.state=RF_CURRENT;
  assert(rf_media_host_mount("rec-async-fixture")==RF_MEDIA_OK);
  assert(rf_media_session_open(&a->media_session,NULL,a)==RF_MEDIA_OK);
  async_sql(&f.writer,"INSERT INTO rec_podcasts(stage,id,ref) "
    "SELECT 0,id,id FROM rec_items WHERE source='show'");
  p->workspace=REC_READER;
  snprintf(p->thread,sizeof p->thread,"%064x",1);
  strcpy(p->rec.playlist,"up-next");
  assert(rec_snapshot_read(&a->store,&p->rec.snapshot));
  p->rec.episode.file=POD_STREAM;
  p->lv.bar=1;
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  rec_activate(a,ELEM_POD_PLAY);
  assert(work.statements==0 && !a->podcast_loading && !a->player.open);
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  p->lv.bar=0;

  /* A pinned UI read of a previously valid selection is not authority. */
  async_sql(&a->store,"BEGIN");
  RFRecSnapshot pinned;
  assert(rec_snapshot_read(&a->store,&pinned));
  async_sql(&f.writer,"BEGIN; UPDATE rec_shows SET known=0 WHERE id='show';"
    "UPDATE cursors SET cursor=cursor WHERE module=3; COMMIT");
  rec_activate(a,ELEM_POD_PLAY);
  assert(!a->podcast_loading && !a->player.open);
  async_sql(&a->store,"ROLLBACK");
  rec_activate(a,ELEM_POD_PLAY);
  assert(!a->podcast_loading && !a->player.open && !p->rec.valid);
  rf_media_session_close(a->media_session);
  assert(rf_media_host_mount(NULL)==RF_MEDIA_OK);
  async_fixture_close(&f);
}

static void check_settings_before_storage(void)
{
  RecAsyncFixture f={0};
  async_fixture_open(&f,0);
  RFPodSettings settings={0};
  assert(sqlite3_errcode(f.app->store.db)==SQLITE_OK);
  rec_podcast_settings(&f.app->store,&settings);
  assert(!settings.ready && settings.available==-1 && settings.wifi==-1);
  assert(sqlite3_errcode(f.app->store.db)==SQLITE_OK); /* No prepare against uncreated tables. */
  async_sql(&f.writer,"BEGIN IMMEDIATE");
  RecUIWork work={0};
  assert(!sqlite3_trace_v2(f.app->store.db,SQLITE_TRACE_PROFILE,trace_rec_ui,&work));
  assert(!rf_podcast_request(&f.app->store,ITEM,1));
  assert(work.statements==0); /* No doomed writer wait before the mailbox exists. */
  assert(!sqlite3_trace_v2(f.app->store.db,0,NULL,NULL));
  async_sql(&f.writer,"ROLLBACK");
  /* Older or interrupted caches may have published their settings row but
   * not the files table. Show those settings without issuing a file query. */
  async_sql(&f.writer,"CREATE TABLE podcast_settings(singleton PRIMARY KEY,allow_other,wifi,usage,available,persisted,error);"
    "INSERT INTO podcast_settings VALUES(1,1,-1,0,67108864,-1,'')");
  rec_podcast_settings(&f.app->store,&settings);
  assert(settings.ready && settings.allow_other && settings.failed==0 && sqlite3_errcode(f.app->store.db)==SQLITE_OK);
  async_fixture_close(&f);
}

static void check_cancel_playlist(void)
{
  /* Cancel before BEGIN, between version and rows, and during the archive VM.
   * Also replace a request before BEGIN without canceling it separately.
   * The same reader must still return the next page and the newer Play. */
  for (int phase=0;phase<4;++phase) {
    RecAsyncFixture f={0};
    int episodes=phase==0 ? 20000 : 5000;
    int replacing=phase==3;
    async_fixture_open(&f,episodes);
    App *a=f.app;
    RFListLoader *l=a->loader;
    f.barrier.pause_begin=phase==0 || replacing;
    f.barrier.pause_sql=phase==1 ? ASYNC_VERSION_SQL : phase==2 ? ASYNC_SLOT_SQL : NULL;
    async_window(a,0);
    RFPodLoadRequest request={.scope="up-next"};
    snprintf(request.id,sizeof request.id,"%064x",1);
    podcast_request_load(a,request);
    assert(SDL_SemWaitTimeout(f.barrier.entered,5000)==0);
    if (replacing) {
      snprintf(request.id,sizeof request.id,"%064x",2);
      podcast_request_load(a,request);
    } else podcast_cancel_load(a);
    assert(a->podcast_loading==replacing);
    RFRange range={56,63};
    assert(prefetch_page(a,range,2)==1);
    assert(SDL_SemPost(f.barrier.release)==0);
    async_wait_ready(l,0);
    SDL_LockMutex(l->lock);
    if (replacing) {
      assert(l->podcast.state==POD_LOAD_READY && f.barrier.slots==episodes);
    } else {
      assert(l->podcast.state==POD_LOAD_IDLE);
      if (phase<2) assert(f.barrier.slots==0);
      else assert(f.barrier.slots>0 && f.barrier.slots<32); /* Bounded VM work, not timing. */
    }
    SDL_UnlockMutex(l->lock);
    assert(prefetch_page(a,range,2)==1 && a->pane->rec.first==56-WIN_OVER);
    if (!replacing) {
      snprintf(request.id,sizeof request.id,"%064x",2);
      podcast_request_load(a,request);
    }
    async_wait_ready(l,1);
    SDL_LockMutex(l->lock);
    assert(l->podcast.value.status==RF_MEDIA_OK && l->podcast.value.start==1);
    assert(!strcmp(l->podcast.value.slots[1].id,request.id));
    SDL_UnlockMutex(l->lock);
    async_fixture_close(&f);
  }
}
#endif
