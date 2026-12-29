/* Exercise the real prepare/paint path at a simulated 60 Hz. The optional
 * profile paces the same replay against wall time; tests don't sleep. */
enum { FLOOR_CHURN_FRAMES=120, FLOOR_CHURN_HZ=8 };
enum { FLOOR_QUIET, FLOOR_WAL, FLOOR_OWN };

static void floor_churn_write(App *app,sqlite3 *writer,int mode,int tick)
{
  if (mode==FLOOR_WAL) {
    CHECK(!sqlite3_exec(writer,"BEGIN; UPDATE rec_state SET next=next||'x';"
      "UPDATE entries SET time=time+1 WHERE module=1 AND thread='synthetic-heartbeat'; COMMIT",
      NULL,NULL,NULL));
  } else if (mode==FLOOR_OWN) {
    RFReading at={.id="003599",.inset=tick};
    CHECK(rf_store_reading(&app->store,RF_FLOOR,app->pane->thread,&at,1)==SQLITE_OK);
  }
}

static void floor_churn_open(App *app,int modal)
{
  Pane *p=app->pane;
  reader_close(&p->reader);
  p->presentation=(RFPresentation){0};
  rf_list_reset(&p->lv);
  refresh_visible_detail(app);
  RFReading reading={0};
  strcpy(reading.id,modal ? "003599" : "003451");
  CHECK(restore_reading(app,&reading));
  prepare_rows(app);
  if (modal) {
    long row=reading_position(app,reading.id);
    CHECK(row>=0);
    p->open_body=1;
    activate_control(app,ELEM_ROWS+(int)row);
    p->open_body=0;
    CHECK(p->reader.text && !strcmp(p->reader.selection,reading.id));
  }
  draw(app);
}

static int floor_churn_point(App *app,RFMarkdown *d,int *x,int *y)
{
  for (int i=0;i<d->count;i++) {
    const RFMarkdownRun *r=&d->runs[i];
    if (!r->url) continue;
    *x=d->box.x+r->x+r->w/2;
    *y=d->box.y+r->row*RF_MD_LINE+RF_MD_LINE/2;
    RFDocTap hit_at=document_target(app,*x,*y,hit(app,*x,*y));
    if (hit_at.serial==d->serial && hit_at.run==i) return 1;
  }
  return 0;
}

static int floor_churn_taps(App *app,sqlite3 *writer,int mode,int modal)
{
  Pane *p=app->pane;
  int delivered=0;
  for (int stage=0;stage<2;stage++) {
    floor_churn_open(app,modal);
    int x=0,y=0,found=0;
    if (modal) found=floor_churn_point(app,&p->reader.doc,&x,&y);
    else for (int i=0;i<p->win_n && !found;i++)
      found=floor_churn_point(app,p->documents+i,&x,&y);
    CHECK(found);
    replay_clock=1000;
    int before=opened;
    route_pointer(app,0,x,y,0);
    CHECK(p->press.serial);
    if (!stage) {
      floor_churn_write(app,writer,mode,0);
      prepare_rows(app);
      draw(app);
    }
    route_pointer(app,2,x,y,0);
    if (stage) {
      CHECK(p->tap.serial);
      floor_churn_write(app,writer,mode,1);
      prepare_rows(app);
      draw(app);
    }
    document_tick(app,1000+DOCUMENT_DOUBLE_MS+1);
    CHECK(opened-before<=1);
    delivered+=opened-before;
    replay_clock=0;
    opened=before;
  }
  return delivered;
}

static int floor_churn_cmp(const void *a,const void *b)
{
  double x=*(const double *)a,y=*(const double *)b;
  return (x>y)-(x<y);
}

static void floor_churn(App *app,sqlite3 *writer,FloorWork *work,int profile)
{
  Pane *p=app->pane;
  /* A long Markdown slot plus a code slot, in a grouped history. */
  CHECK(!sqlite3_exec(writer,"CREATE TABLE rec_state(stage INTEGER PRIMARY KEY,status TEXT,next TEXT);"
    "INSERT INTO rec_state VALUES(1,'current','');"
    "INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'synthetic-heartbeat','beat',0,'Fixture','tick');"
    "CREATE TEMP TABLE report_original AS SELECT markdown FROM documents WHERE module=2 AND owner='root-0001'"
    " AND id='003599' AND slot=0;"
    "UPDATE documents SET markdown=markdown||replace(hex(zeroblob(360)), '00',"
    " '\n\n### Review sample\n\nA **synthetic** result with [guide](https://example.invalid/guide).')"
    " WHERE module=2 AND owner='root-0001' AND id='003599' AND slot=0;",NULL,NULL,NULL));
  int tier=p->tier;
  p->tier=3;
  for (int modal=0;modal<2;modal++) {
    int expected_scroll[FLOOR_CHURN_FRAMES]={0},expected_rows[FLOOR_CHURN_FRAMES]={0};
    RFReading expected_anchor[FLOOR_CHURN_FRAMES]={0};
    unsigned expected_pages=0,expected_parses=0;
    for (int mode=FLOOR_QUIET;mode<=FLOOR_OWN;mode++) {
      floor_churn_open(app,modal);
      CHECK(!modal || p->reader.doc.has_pieces);
      double samples[FLOOR_CHURN_FRAMES],sum=0,draw_max=0;
      FloorWork before=*work;
      unsigned parses=markdown_parses;
      int scroll_errors=0,geometry_errors=0,over_budget=0;
      const Uint64 start=SDL_GetPerformanceCounter(),freq=SDL_GetPerformanceFrequency();
      p->down=!modal;
      for (int i=0;i<FLOOR_CHURN_FRAMES;i++) {
        if (profile) {
          Uint64 due=start+freq*(unsigned)i/60,now=SDL_GetPerformanceCounter();
          if (due>now) SDL_Delay((Uint32)((due-now)*1000/freq));
        }
        if ((i+1)*FLOOR_CHURN_HZ/60!=i*FLOOR_CHURN_HZ/60) floor_churn_write(app,writer,mode,i);
        if (modal) sheet_scroll(app,i<90 ? 23 : -23);
        else {
          p->lv.pos+=i<80 ? -70 : 70;
          p->lv.drag_anchor=p->lv.pos-14;
        }
        Uint64 began=SDL_GetPerformanceCounter();
        prepare_rows(app);
        double ms=floor_elapsed(began);
        samples[i]=ms;
        sum+=ms;
        over_budget+=ms>1000.0/60;
        draw(app);
        draw_max=fmax(draw_max,floor_elapsed(began));
        if (modal) {
          CHECK(p->reader.text);
          if (mode==FLOOR_QUIET) {
            expected_scroll[i]=p->reader.scroll;
            expected_rows[i]=p->reader.doc.rows;
          } else scroll_errors+=expected_scroll[i]!=p->reader.scroll || expected_rows[i]!=p->reader.doc.rows;
        } else {
          RFRange visible=rf_list_range(&p->lv,area_height(app),CHAT_ESTIMATE,total_rows(app));
          RFReading anchor={0};
          capture_reading(p,&anchor);
          geometry_errors+=(long)visible.first<p->lv.first || (long)visible.end>p->lv.first+p->lv.measured ||
            p->lv.pos-p->lv.drag_anchor!=14 || !anchor.id[0];
          if (mode==FLOOR_QUIET) expected_anchor[i]=anchor;
          else scroll_errors+=strcmp(expected_anchor[i].id,anchor.id)!=0 || expected_anchor[i].inset!=anchor.inset;
        }
      }
      p->down=0;
      unsigned parsed=markdown_parses-parses,pages=work->pages-before.pages;
      FloorWork after=*work;
      int taps=floor_churn_taps(app,writer,mode,modal);
      if (profile) {
        qsort(samples,FLOOR_CHURN_FRAMES,sizeof *samples,floor_churn_cmp);
        printf("%s %-5s 120 frames: prepare mean/p95/max %.3f/%.3f/%.3f ms, over 16.7ms %d, max with paint %.3f ms; "
          "%u SQL (%llu VM steps), %u pages, %u doc reads, %u body reads, %u md_parse; taps %d/2, scroll errors %d/%d\n",
          modal ? "report " : "preview",mode==FLOOR_QUIET ? "quiet" : mode==FLOOR_WAL ? "WAL" : "own",
          sum/FLOOR_CHURN_FRAMES,samples[113],samples[119],over_budget,draw_max,after.statements-before.statements,
          (unsigned long long)(after.vm_steps-before.vm_steps),pages,after.documents-before.documents,
          after.bodies-before.bodies,parsed,taps,scroll_errors,geometry_errors);
      } else {
        CHECK(taps==2 && !scroll_errors && !geometry_errors);
        if (modal) CHECK(!pages && !parsed);
        if (mode==FLOOR_QUIET) { expected_pages=pages; expected_parses=parsed; }
        else CHECK(pages==expected_pages && parsed==expected_parses);
      }
    }
  }
  reader_close(&p->reader);
  p->presentation=(RFPresentation){0};
  p->tier=tier;
  CHECK(!sqlite3_exec(writer,"UPDATE documents SET markdown=(SELECT markdown FROM report_original) WHERE module=2"
    " AND owner='root-0001' AND id='003599' AND slot=0; DROP TABLE report_original;",NULL,NULL,NULL));
  rf_list_reset(&p->lv);
  refresh_visible_detail(app);
  p->lv.pos=rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-area_height(app);
  prepare_rows(app);
}
