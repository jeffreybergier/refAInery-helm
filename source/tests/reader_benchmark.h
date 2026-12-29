/* Included by render_loop_test.c. Run with SDL_VIDEODRIVER=dummy
 * build/render-loop-test --reader-benchmark from the repository root. */
static char *reader_fixture(void)
{
  FILE *f=fopen("source/tests/fixtures/reader-performance.md","rb");
  char *s=malloc(32768);
  CHECK(f && s);
  size_t n=fread(s,1,32768,f);
  CHECK(n>10000 && n<32768 && feof(f) && !ferror(f));
  fclose(f);
  s[n]=0;
  return s;
}

static void reader_fixture_store(App *app,const char *body)
{
  Pane *p=app->pane;
  p->module=RF_FLOOR;
  strcpy(p->thread,"reader-fixture");
  CHECK(rf_store_open(&app->store,":memory:")==SQLITE_OK);
  CHECK(!sqlite3_exec(app->store.db,
    "CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,tier INTEGER);"
    "INSERT INTO noc_transcripts VALUES('reader-fixture',2);",NULL,NULL,NULL));
  sqlite3_stmt *insert=NULL;
  CHECK(!sqlite3_prepare_v2(app->store.db,
    "INSERT INTO documents VALUES(2,'reader-fixture',?1,'',0,'rf-md-1','desc:2',1,'',length(?2),?2,'[]','','')",
    -1,&insert,NULL));
  CHECK(!sqlite3_bind_text(insert,1,"full",-1,SQLITE_STATIC));
  CHECK(!sqlite3_bind_text(insert,2,body,-1,SQLITE_STATIC));
  CHECK(sqlite3_step(insert)==SQLITE_DONE);
  CHECK(!sqlite3_reset(insert));
  const char *cut=strstr(body,"## An incident replay");
  CHECK(cut && cut-body<8192);
  CHECK(!sqlite3_bind_text(insert,1,"preview",-1,SQLITE_STATIC));
  CHECK(!sqlite3_bind_text(insert,2,body,(int)(cut-body),SQLITE_STATIC));
  CHECK(sqlite3_step(insert)==SQLITE_DONE);
  CHECK(!sqlite3_finalize(insert));
}

static void reader_bench_frame(App *app,RFReader *r)
{
  rf_ui_begin(&app->ui,app->renderer,app->theme,++app->frame,8);
  reader_draw(app,r,app->width,app->height);
  SDL_RenderPresent(app->renderer);
}

static int by_time(const void *a,const void *b)
{
  Uint64 x=*(const Uint64 *)a,y=*(const Uint64 *)b;
  return (x>y)-(x<y);
}

static void reader_bench_report(const char *label,Uint64 *samples,int n)
{
  CHECK(n>0);
  qsort(samples,(size_t)n,sizeof *samples,by_time);
  double ms=1000./SDL_GetPerformanceFrequency();
  printf("%-25s n=%4d  p50=%7.3f  p95=%7.3f  max=%7.3f ms\n",
    label,n,samples[n/2]*ms,samples[(n-1)*95/100]*ms,samples[n-1]*ms);
}

static void reader_benchmark(App *app)
{
  enum { N=31, STEPS=100 };
  Uint64 parse[N],full[N],preview[N],open[N],first[N],ready[N],scroll[N*STEPS];
  int nscroll=0;
  char *body=reader_fixture();
  app->width=320; app->height=568;
  CHECK(!SDL_RenderSetLogicalSize(app->renderer,320,568));
  reader_fixture_store(app,body);
  RFEntry entry={.id="full",.doc_state=RF_DOC_READY};
  RFEntry compact={.id="preview",.doc_state=RF_DOC_READY};
  RFReader *r=&app->pane->reader;
  for (int i=-1;i<N;i++) { /* one warm-up for system font initialization */
    RFMarkdown d={0};
    Uint64 t=SDL_GetPerformanceCounter();
    CHECK(rf_md_piece(&d,body,1,0));
    Uint64 p=SDL_GetPerformanceCounter();
    CHECK(rf_md_reflow(&d,320,NULL));
    Uint64 f=SDL_GetPerformanceCounter();
    if (i<0) printf("fixture: %zu bytes, %d blocks, %d rows, %d runs\n",strlen(body),d.nblocks,d.rows,d.count);
    rf_markdown_clear(&d);
    Uint64 c=SDL_GetPerformanceCounter();
    CHECK(entry_document(app,&d,&compact,"",252,1) && !d.incomplete);
    Uint64 v=SDL_GetPerformanceCounter();
    rf_markdown_clear(&d);
    rf_ui_purge(&app->ui);
    r->text=sqlite3_mprintf("%s",body);
    Uint64 start=SDL_GetPerformanceCounter();
    CHECK(entry_document(app,&r->doc,&entry,r->text,320,0) && !r->doc.incomplete);
    Uint64 opened_at=SDL_GetPerformanceCounter();
    reader_bench_frame(app,r);
    Uint64 first_at=SDL_GetPerformanceCounter();
    int passes=1;
    while (app->ui.next_frame && passes++<20) reader_bench_frame(app,r);
    CHECK(!app->ui.next_frame);
    Uint64 ready_at=SDL_GetPerformanceCounter();
    if (i>=0) {
      parse[i]=p-t; full[i]=f-p; preview[i]=v-c;
      open[i]=opened_at-start; first[i]=first_at-start; ready[i]=ready_at-start;
    }
    for (int j=0;j<STEPS;j++) {
      int prior=r->scroll;
      Uint64 begin=SDL_GetPerformanceCounter();
      reader_scroll(r,320,568,96);
      reader_bench_frame(app,r);
      if (prior==r->scroll) break;
      if (i>=0) scroll[nscroll++]=SDL_GetPerformanceCounter()-begin;
    }
    CHECK(strstr(rf_md_copy(&r->doc,r->doc.nblocks-1),"lantern"));
    reader_close(r);
  }
  reader_bench_report("parse only",parse,N);
  reader_bench_report("eager layout only",full,N);
  reader_bench_report("compact preview prepare",preview,N);
  reader_bench_report("full reader prepare",open,N);
  reader_bench_report("open through first paint",first,N);
  reader_bench_report("open until ink settled",ready,N);
  reader_bench_report("scroll step + paint",scroll,nscroll);
  rf_ui_purge(&app->ui);
  rf_store_close(&app->store);
  free(body);
}
