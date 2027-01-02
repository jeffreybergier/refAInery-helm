/* Shared update/layout/draw on a 320x568 synthetic FLOOR workspace. The
 * optional profile prints wall time; regressions assert work and geometry. */
#include <unistd.h>

typedef struct {
  unsigned sessions, pages, documents, bodies, statements;
  uint64_t vm_steps;
  int entry_page_steps;
  sqlite3 *redact_during_refill;
} FloorWork;

static int floor_trace(unsigned event, void *context, void *stmt, void *sql)
{
  (void)sql;
  FloorWork *work=context;
  const char *query=sqlite3_sql(stmt);
  if (event==SQLITE_TRACE_PROFILE) {
    int steps=sqlite3_stmt_status(stmt,SQLITE_STMTSTATUS_VM_STEP,1);
    work->vm_steps+=(unsigned)steps;
    if (strstr(query,"LEFT JOIN entry_meta m ON m.module=e.module") && strstr(query,"LIMIT ?4 OFFSET ?3"))
      work->entry_page_steps=steps;
    return 0;
  }
  ++work->statements;
  if (strstr(query,"FROM sessions ORDER BY modified DESC")) ++work->sessions;
  if (strstr(query,"LEFT JOIN entry_meta m ON m.module=e.module") &&
      (strstr(query,"LIMIT ?4 OFFSET ?3") || strstr(query,"FROM page p CROSS JOIN entries"))) ++work->pages;
  if (strstr(query,"FROM documents WHERE module=") || strstr(query,"CROSS JOIN documents d")) {
    ++work->documents;
    if (work->redact_during_refill && strstr(query,"d.slot BETWEEN")) {
      /* Commit after the window's entries have been read, before it can
       * publish layouts. A cached ready card must not survive this refill. */
      RFStore writer={work->redact_during_refill};
      work->redact_during_refill=NULL;
      CHECK(rf_store_entry_meta(&writer,RF_FLOOR,"root-0001","003599",0,1,"","","",0,"","")==SQLITE_OK);
    }
  }
  if (strstr(query,"SELECT e.body FROM entries")) ++work->bodies;
  return 0;
}

static void floor_fixture(RFStore *store)
{
  CHECK(!sqlite3_exec(store->db,
    "BEGIN;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<800) "
    "INSERT INTO requests(id,status,received,run,goal,root) "
    "SELECT printf('request-%04d',i),'running',"
    "CASE WHEN i BETWEEN 2 AND 8 THEN '2026-01-02T00:00:00Z' ELSE '2026-01-01T00:00:00Z' END,"
    "printf('run-%04d',i),printf('Review synthetic goal %04d',i),'Coordinator' FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<800),"
    "k(prefix,kind,root) AS (VALUES('root','Coordinator',1),('child','Researcher',0),('pi','',0)) "
    "INSERT INTO sessions(key,title,modified,unread,m_run,m_request,m_kind,m_agent,is_root,depth) "
    "SELECT printf('%s-%04d',prefix,i),printf('%s session %04d',prefix,i),i,i%3=0,"
    "CASE WHEN kind!='' THEN printf('run-%04d',i) ELSE '' END,"
    "CASE WHEN kind!='' THEN printf('request-%04d',i) ELSE '' END,kind,prefix,root,1-root FROM n,k;"
    "INSERT INTO noc_transcripts VALUES('root-0001','',0,2),('child-0001','',0,3);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<3600) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,CASE WHEN i%3=0 THEN 'child-0001' ELSE 'root-0001' END,printf('%06d',i),i,"
    "'Agent',printf('Literal fallback for card %d',i),CASE WHEN i%11=0 THEN 'thinking' ELSE 'answer' END,1700000000000+60000*i FROM n;"
    "INSERT INTO documents(module,owner,id,box,slot,profile,ref,state,revision,bytes,markdown,assets,title,subtitle) "
    "SELECT 2,thread,entries.id,'',p.slot,'rf-md-1','desc:'||tier,1,'fixture',0,"
    "CASE WHEN p.slot=0 THEN printf('**Card %s**: progress report with [guide](https://example.invalid/guide).',entries.id) "
    "||CASE time%10 WHEN 1 THEN printf('\n\n## 観測記録 %d — سجل المحطة\n\n"
    "Ridge %d: **雨が降った**; révision %d. 👩🏽‍🔬 é, नमस्ते, Καλημέρα.\n\n"
    "> تقرير %d: compare samples `B-%04d` before closing.\n\n',time,time*3,time*7,time*11,time) "
    "||replace(hex(zeroblob(480)), '00', printf('標本%d ',time%97)) "
    "WHEN 2 THEN printf(' — 日本語の測定値は%d。 **التقرير** %d. Проверка %d.',time,time*3,time*5) "
    "ELSE '' END "
    "ELSE '```\nresult = synthetic_check();\n```' END,'[]','','' "
    "FROM entries JOIN noc_transcripts ON noc_transcripts.id=thread CROSS JOIN (SELECT 0 AS slot UNION ALL SELECT 1) p;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<720) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,'pi-0001',printf('%06d',i),i,'Agent',"
    "CASE WHEN i=720 THEN replace(hex(zeroblob(800)),'00','detail ') ELSE printf('Pi card %d',i) END,"
    "'answer',1700000000000+60000*i FROM n;"
    "COMMIT;",NULL,NULL,NULL));
}

static double floor_elapsed(Uint64 start)
{
  return 1000.0*(SDL_GetPerformanceCounter()-start)/SDL_GetPerformanceFrequency();
}

static int floor_doc_slot(Pane *pane, const char *id)
{
  for (int i=0;i<pane->win_n;i++) if (!strcmp(pane->win_entries[i].id,id)) return i;
  return -1;
}

static void floor_scroll_profile(App *app, FloorWork *work, int profile, const char *label)
{
  Pane *pane=app->pane;
  double worst=0, slowest=0, sum=0;
  /* A drag walks out of the cold window, then reverses through the same
   * cards. Track newly shaped previews, not just statements per page. */
  int refills=0;
  unsigned pages=work->pages;
  pane->down=1;
  for (int frame=0;frame<120;frame++) {
    pane->lv.pos+=frame<80 ? -110 : 110;
    CHECK(pane->lv.pos>0);
    pane->lv.drag_anchor=pane->lv.pos-14;
    int first=pane->win_first, count=pane->win_n;
    unsigned previous[WIN_ROWS];
    for (int i=0;i<count;i++) previous[i]=pane->documents[i].serial;
    long anchor=rf_list_index(&pane->lv,(int)pane->lv.pos,CHAT_ESTIMATE);
    int inset=(int)pane->lv.pos-rf_list_y(&pane->lv,anchor,CHAT_ESTIMATE);
    FloorWork before=*work;
    Uint64 start=SDL_GetPerformanceCounter();
    prepare_rows(app);
    double prepare=floor_elapsed(start);
    if (profile) draw(app);
    double elapsed=floor_elapsed(start);
    if (elapsed>worst) worst=elapsed;
    if (prepare>slowest) slowest=prepare;
    sum+=elapsed;
    RFRange visible=rf_list_range(&pane->lv,area_height(app),CHAT_ESTIMATE,total_rows(app));
    CHECK((long)visible.first>=pane->lv.first && (long)visible.end<=pane->lv.first+pane->lv.measured);
    CHECK(pane->lv.pos-pane->lv.drag_anchor==14);
    if (first!=pane->win_first || count!=pane->win_n) {
      int shaped=0;
      for (int i=0;i<pane->win_n;i++) {
        int old=pane->win_first+i-first;
        if (pane->documents[i].serial && (old<0 || old>=count || pane->documents[i].serial!=previous[old])) ++shaped;
      }
      ++refills;
      if (profile) printf("%s refill %02d %s: %d->%d; %d new of %d; %u pages, %u doc queries; "
                          "%.3f ms prepare, %.3f ms with draw\n",label,refills,frame<80 ? "older" : "newer",
                          first,pane->win_first,shaped,pane->win_n,work->pages-before.pages,
                          work->documents-before.documents,prepare,elapsed);
      else {
        if (refills==1) CHECK(shaped<=5); /* Keep the first refill cheap. */
        CHECK(shaped<=16); /* Don't replace fewer page reads with an oversized layout burst. */
      }
      int top=rf_list_y(&pane->lv,anchor,CHAT_ESTIMATE), end=rf_list_y(&pane->lv,anchor+1,CHAT_ESTIMATE);
      CHECK((int)pane->lv.pos==top+SDL_min(inset,end-top-1));
    }
  }
  pane->down=0;
  CHECK(refills>=3);
  RFReading saved={0};
  capture_reading(pane,&saved);
  CHECK(*saved.id);
  if (profile) {
    printf("%s 120 frames: %u pages; %.2f ms mean, %.2f ms worst prepare (%.2f ms including draw)\n",
           label,work->pages-pages,sum/120,slowest,worst);
    Uint64 start=SDL_GetPerformanceCounter();
    CHECK(restore_reading(app,&saved));
    printf("%s saved anchor lookup and prepare: %.3f ms\n",label,floor_elapsed(start));
  } else {
    if (work->pages-pages>7) fprintf(stderr,"%s: %u pages, %d refills\n",label,work->pages-pages,refills);
    CHECK(work->pages-pages<=7); /* Sustained older scroll followed by reversal. */
    FloorWork before=*work;
    int slot=floor_doc_slot(pane,saved.id);
    CHECK(slot>=0);
    unsigned serial=pane->documents[slot].serial;
    remember_reading(app);
    CHECK(!strcmp(pane->reading.id,saved.id) && pane->reading.inset==saved.inset);
    prepare_rows(app);
    CHECK(work->pages==before.pages && pane->documents[slot].serial==serial);
  }
}

/* Force a refill with the reading anchor still in the overlapping rows. */
static void floor_overlap(App *app, sqlite3 *writer)
{
  Pane *p=app->pane;
  RFListView *v=&p->lv;
  CHECK(p->win_n>6);
  long row=v->first+v->measured-2;
  v->pos=rf_list_y(v,row,86)+7;
  v->drag_anchor=v->pos-14;
  RFReading before={0}, after={0};
  capture_reading(p,&before);
  int slot=floor_doc_slot(p,before.id), first=p->win_first;
  CHECK(slot>=0 && p->documents[slot].has_pieces);
  unsigned serial=p->documents[slot].serial;
  if (writer) {
    char *sql=sqlite3_mprintf("BEGIN; UPDATE documents SET markdown='Edited on the worker' "
      "WHERE owner='root-0001' AND id=%Q AND slot=0; "
      "UPDATE documents SET slot=3 WHERE owner='root-0001' AND id=%Q AND slot=1; COMMIT;",before.id,before.id);
    CHECK(sql && !sqlite3_exec(writer,sql,NULL,NULL,NULL));
    sqlite3_free(sql);
  }
  prepare_rows(app);
  capture_reading(p,&after);
  if (p->win_first==first || strcmp(before.id,after.id) || before.inset!=after.inset)
    fprintf(stderr,"FLOOR refill (%s): %d to %d, %s +%d to %s +%d\n",writer ? "edited" : "unchanged",
            first,p->win_first,before.id,before.inset,after.id,after.inset);
  CHECK(p->win_first!=first && !strcmp(before.id,after.id) && before.inset==after.inset);
  CHECK(v->pos-v->drag_anchor==14);
  slot=floor_doc_slot(p,before.id);
  CHECK(slot>=0 && p->documents[slot].has_pieces);
  RFMarkdown *doc=p->documents+slot;
  if (!writer) CHECK(doc->serial==serial);
  else {
    CHECK(doc->serial!=serial && doc->nblocks==1);
    const char *edited=rf_md_copy(doc,0);
    CHECK(edited && !strcmp(edited,"Edited on the worker"));
    activate_control(app,ELEM_ROWS+(int)row);
    CHECK(p->reader.text && !strcmp(p->reader.text,"Edited on the worker"));
    /* Revoking the projected tier invalidates the reader and the window. */
    CHECK(!sqlite3_exec(writer,"UPDATE noc_transcripts SET tier=1 WHERE id='root-0001'",NULL,NULL,NULL));
    refresh_visible_detail(app);
    prepare_rows(app);
    slot=floor_doc_slot(p,before.id);
    CHECK(!p->reader.text && slot>=0 && p->win_entries[slot].doc_state==RF_DOC_STALE);
    const char *legacy=rf_md_copy(p->documents+slot,0);
    CHECK(legacy && !strncmp(legacy,"Literal fallback for card",25));
    CHECK(!sqlite3_exec(writer,"UPDATE noc_transcripts SET tier=2 WHERE id='root-0001'",NULL,NULL,NULL));
    RFStore external={writer};
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"root-0001",before.id,0,1,"","","",0,"","")==SQLITE_OK);
    refresh_visible_detail(app);
    prepare_rows(app);
    slot=floor_doc_slot(p,before.id);
    CHECK(slot>=0 && p->win_entries[slot].redacted && !p->documents[slot].serial);
  }
}

static void floor_cached_authority(App *app, sqlite3 *writer)
{
  Pane *p=app->pane;
  RFReading saved={0};
  capture_reading(p,&saved);
  int k=floor_doc_slot(p,saved.id);
  CHECK(k>=0 && p->documents[k].has_pieces);
  long row=rf_list_index(&p->lv,(int)p->lv.pos,CHAT_ESTIMATE);
  CHECK(!sqlite3_exec(writer,"UPDATE noc_transcripts SET tier=1 WHERE id='root-0001'",NULL,NULL,NULL));
  /* The next input can arrive before a worker notification. Do not reopen
   * the old authorized card (even as a different fallback). */
  activate_control(app,ELEM_ROWS+(int)row);
  CHECK(!p->reader.text);
  CHECK(!SDL_SetClipboardText("unchanged"));
  document_copy(app,p->documents+k,0);
  char *clipboard=SDL_GetClipboardText();
  CHECK(clipboard && !strcmp(clipboard,"unchanged"));
  SDL_free(clipboard);
  p->down=1;
  prepare_rows(app); /* Still inside the same measured window, mid-drag. */
  p->down=0;
  k=floor_doc_slot(p,saved.id);
  CHECK(k>=0 && p->win_entries[k].doc_state==RF_DOC_STALE && !p->documents[k].has_pieces);
  CHECK(!strncmp(rf_md_copy(p->documents+k,0),"Literal fallback for card",25));
  CHECK(!sqlite3_exec(writer,"UPDATE noc_transcripts SET tier=2 WHERE id='root-0001'",NULL,NULL,NULL));
  prepare_rows(app);
  k=floor_doc_slot(p,saved.id);
  CHECK(k>=0 && p->documents[k].has_pieces);
  activate_control(app,ELEM_ROWS+(int)row);
  CHECK(p->reader.text);
  draw(app);
  RFMarkdown *doc=&p->reader.doc;
  int link=-1;
  for (int i=0;i<doc->count;i++) if (doc->runs[i].url) { link=i; break; }
  CHECK(link>=0);
  int x=doc->box.x+doc->runs[link].x+1, y=doc->box.y+doc->runs[link].row*RF_MD_LINE+1;
  int id=hit(app,x,y);
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id) && p->tap.serial && p->tap.run==link);
  int urls=opened;
  RFStore external={writer};
  CHECK(rf_store_entry_meta(&external,RF_FLOOR,p->thread,saved.id,0,1,"","","",0,"","")==SQLITE_OK);
  document_tick(app,SDL_GetTicks()+DOCUMENT_DOUBLE_MS+1);
  CHECK(opened==urls);
  document_copy(app,&p->reader.doc,0);
  clipboard=SDL_GetClipboardText();
  CHECK(clipboard && !strcmp(clipboard,"unchanged"));
  SDL_free(clipboard);
  prepare_rows(app);
  CHECK(!p->reader.text);
  CHECK(rf_store_entry_meta(&external,RF_FLOOR,p->thread,saved.id,0,0,"","","",0,"","")==SQLITE_OK);
  prepare_rows(app);
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
  prepare_rows(app);
  capture_reading(p,&saved);
  CHECK(*saved.id);
  p->lv.fling=1;
  p->lv.velocity=-200;
  CHECK(!sqlite3_exec(writer,"UPDATE requests SET goal='During fling' WHERE id='request-0001'",NULL,NULL,NULL));
  prepare_rows(app);
  CHECK(p->lv.fling && p->lv.velocity==-200);
  RFReading current={0};
  capture_reading(p,&current);
  CHECK(!strcmp(current.id,saved.id) && current.inset==saved.inset);
  p->lv.fling=0;
  p->lv.velocity=0;
}

static void floor_copy_across_commit(App *app,RFStore *writer,int repaint)
{
  Pane *p=app->pane;
  draw(app);
  RFMarkdown *doc=&p->reader.doc;
  int x=doc->box.x+2,y=doc->box.y+2;
  int id=hit(app,x,y);
  CHECK(document_at(app,x,y)==doc);
  CHECK(!SDL_SetClipboardText("unchanged"));
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id) && p->tap.serial);
  CHECK(rf_store_entry(writer,RF_FLOOR,p->thread,"older-copy-backfill",-300,"Fixture","Older backfilled event")==SQLITE_OK);
  if (repaint) { prepare_rows(app); draw(app); }
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id));
  char *clipboard=SDL_GetClipboardText();
  CHECK(clipboard && strstr(clipboard,"Card 003599: progress report"));
  SDL_free(clipboard);
  CHECK(!sqlite3_exec(writer->db,"DELETE FROM entries WHERE module=2 AND id='older-copy-backfill'",NULL,NULL,NULL));
}

static void floor_tap_across_commit(App *app,sqlite3 *writer)
{
  Pane *p=app->pane;
  const char *event="003599";
  RFStore external={writer};
  CHECK(!sqlite3_exec(writer,"UPDATE documents SET markdown=markdown||"
    "replace(hex(zeroblob(8)),'00',char(10)||char(10)||'Extra paragraph.') "
    "WHERE module=2 AND owner='root-0001' AND id='003599' AND slot=0",NULL,NULL,NULL));
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
  for (int change=0;change<4;change++) {
    prepare_rows(app);
    draw(app);
    int slot=floor_doc_slot(p,event);
    CHECK(slot>=0 && p->win_entries[slot].doc_state==RF_DOC_READY);
    RFMarkdown *doc=p->documents+slot;
    int more=change==1;
    int x=doc->box.x+2,y=doc->box.y+(more ? doc->box.h+9 : 2),id=hit(app,x,y);
    CHECK(id>=ELEM_ROWS && doc->targets && document_at(app,x,y)==doc);
    document_press(app,x,y,id);
    if (more) CHECK(rf_store_cursor_set(&external,RF_MESS,"unrelated-before-release")==SQLITE_OK);
    CHECK(document_release(app,x,y,id) && p->tap.serial);
    if (change==0) CHECK(!sqlite3_exec(writer,"INSERT INTO entries(module,thread,id,time,author,body) "
      "VALUES(2,'root-0001','older-backfill',-100,'Fixture','Older backfilled event')",NULL,NULL,NULL));
    if (change==2) CHECK(!sqlite3_exec(writer,"UPDATE documents SET markdown=replace(markdown,'progress','changed progress') "
      "WHERE module=2 AND owner='root-0001' AND id='003599' AND slot=0",NULL,NULL,NULL));
    if (change==3) CHECK(rf_store_entry_meta(&external,RF_FLOOR,p->thread,event,0,1,"","","",0,"","")==SQLITE_OK);
    Uint32 due=SDL_GetTicks()+DOCUMENT_DOUBLE_MS+1;
    document_tick(app,due);
    if (change==1) CHECK(p->reader.text && !p->tap.serial); /* No FLOOR invalidation. */
    else {
      CHECK(!p->reader.text && p->tap.serial); /* Repaint before dispatch. */
      prepare_rows(app);
      draw(app);
      document_tick(app,due+1);
    }
    if (change>=2) CHECK(!p->reader.text);
    else {
      CHECK(p->reader.text && !strcmp(p->reader.selection,event));
      floor_copy_across_commit(app,&external,change==0);
    }
    reader_close(&p->reader);
  }
  CHECK(rf_store_entry_meta(&external,RF_FLOOR,p->thread,event,0,0,"","","",0,"","")==SQLITE_OK);
  CHECK(!sqlite3_exec(writer,"DELETE FROM entries WHERE module=2 AND thread='root-0001' AND id='older-backfill';"
    "UPDATE documents SET markdown=replace("
    "substr(markdown,1,instr(markdown,char(10)||char(10)||'Extra paragraph.')-1),'changed progress','progress') "
    "WHERE module=2 AND owner='root-0001' AND id='003599' AND slot=0",NULL,NULL,NULL));
  prepare_rows(app);
}

/* A backfill repaint can retain the press without retaining its cached
 * layout. Releasing over a different link in that same block must not
 * dispatch the new link (or reinterpret the gesture as a body open). */
static void floor_release_other_link(App *app,sqlite3 *writer)
{
  Pane *p=app->pane;
  const char *event="003599";
  RFStore external={writer};
  CHECK(!sqlite3_exec(writer,"UPDATE documents SET markdown="
    "'[a](https://example.invalid/guide) [b](https://example.invalid/other)' "
    "WHERE owner='root-0001' AND id='003599' AND slot=0",NULL,NULL,NULL));
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
  prepare_rows(app);
  draw(app);
  int slot=floor_doc_slot(p,event);
  CHECK(slot>=0);
  RFMarkdown *d=&p->documents[slot];
  int first=-1,second=-1;
  for (int i=0;i<d->count;++i) if (d->runs[i].url) {
    if (first<0) first=i;
    else { second=i; break; }
  }
  CHECK(first>=0 && second>=0 && d->runs[first].row==d->runs[second].row);
  int x=d->box.x+d->runs[first].x+1, y=d->box.y+d->runs[first].row*RF_MD_LINE+1;
  int id=hit(app,x,y);
  p->down=1;
  document_press(app,x,y,id);
  CHECK(p->press.serial==d->serial && p->press.run==first);
  CHECK(rf_store_entry(&external,RF_FLOOR,"root-0001","older-backfill-link",-200,"Fixture","Older link backfill")==SQLITE_OK);
  prepare_rows(app);
  draw(app);
  slot=floor_doc_slot(p,event);
  CHECK(slot>=0);
  d=&p->documents[slot];
  CHECK(d->serial==p->press.serial && d->count>second && d->runs[second].url);
  x=d->box.x+d->runs[second].x+1;
  y=d->box.y+d->runs[second].row*RF_MD_LINE+1;
  p->down=0;
  CHECK(document_release(app,x,y,hit(app,x,y)) && !p->tap.serial && !p->reader.text);

  x=d->box.x+d->runs[first].x+1;
  y=d->box.y+d->runs[first].row*RF_MD_LINE+1;
  id=hit(app,x,y);
  int urls=opened;
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id) && p->tap.serial);
  document_tick(app,SDL_GetTicks()+DOCUMENT_DOUBLE_MS+1);
  CHECK(opened==urls+1 && !p->reader.text);
  opened=urls; /* The later wrapped-link fixture counts its own opens. */

  CHECK(!sqlite3_exec(writer,"DELETE FROM entries WHERE module=2 AND thread='root-0001' AND id='older-backfill-link';"
    "UPDATE documents SET markdown=printf("
    "'**Card %s**: progress report with [guide](https://example.invalid/guide).',id) "
    "WHERE owner='root-0001' AND id='003599' AND slot=0",NULL,NULL,NULL));
  prepare_rows(app);
}

static int floor_revoke_on_worker(void *context)
{
  RFStore store;
  CHECK(rf_store_open(&store,context)==SQLITE_OK);
  CHECK(rf_store_entry_meta(&store,RF_FLOOR,"root-0001","003599",0,1,"","","",0,"","")==SQLITE_OK);
  rf_store_close(&store);
  return 0;
}

/* A separate connection can commit after preparation and before the
 * actual present, without ever posting a worker revision or wake event. */
static void floor_before_present(App *app,sqlite3 *writer)
{
  unsigned prior_presents=presents;
  Pane *p=app->pane;
  RFStore external={writer};
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  for (int ghost=0;ghost<2;++ghost) {
    app->slide=app->entering=0;
    rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
    prepare_rows(app);
    int slot=floor_doc_slot(p,"003599");
    CHECK(slot>=0 && p->documents[slot].has_pieces);
    long row=p->count-1-p->win_first-slot;
    if (ghost) {
      freeze_outgoing(app);
      CHECK(app->ghost.view.rows.kind==RF_ROWS_ENTRIES);
      app->slide=1;
    } else {
      activate_control(app,ELEM_ROWS+(int)row);
      CHECK(p->reader.text && p->reader.doc.has_pieces);
      prepare_rows(app);
    }
    /* Unrelated commits cannot invalidate either presentation. */
    RFStoreVersion version=p->chat_version;
    unsigned serial=ghost ? 0 : p->reader.doc.serial;
    CHECK(rf_store_cursor_set(&external,RF_MESS,ghost ? "unrelated-ghost" : "unrelated-modal")==SQLITE_OK);
    CHECK(render_frame(app,NULL)==0);
    CHECK(rf_store_same_version(p->chat_version,version));
    if (ghost) CHECK(app->ghost.view.rows.kind==RF_ROWS_ENTRIES);
    else CHECK(p->reader.text && p->reader.doc.serial==serial);
    SDL_Thread *worker=SDL_CreateThread(floor_revoke_on_worker,"floor-fixture",
                                        (void *)sqlite3_db_filename(writer,"main"));
    CHECK(worker);
    SDL_WaitThread(worker,NULL);
    CHECK(render_frame(app,NULL)==0);
    CHECK(!p->reader.text);
    if (ghost) CHECK(app->ghost.view.rows.kind!=RF_ROWS_ENTRIES);
    slot=floor_doc_slot(p,"003599");
    CHECK(slot>=0 && p->win_entries[slot].redacted && !p->documents[slot].serial);
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"root-0001","003599",0,0,"","","",0,"","")==SQLITE_OK);
  }
  app->slide=0;
  CHECK(!sqlite3_exec(writer,"INSERT INTO outbox(operation,module,thread,body,created,state)"
    " VALUES('floor-present-pending',2,'root-0001','Pending body',1,0)",NULL,NULL,NULL));
  prepare_rows(app);
  CHECK(p->pending_n==1);
  activate_control(app,ELEM_ROWS+(int)p->count);
  CHECK(p->reader.text && !strcmp(p->reader.text,"Pending body"));
  reader_scroll(&p->reader,app->width,reader_height(app),0);
  CHECK(rf_md_copy(&p->reader.doc,0));
  freeze_outgoing(app);
  CHECK(app->ghost.view.rows.pending_n==1);
  app->slide=1;
  CHECK(!sqlite3_exec(writer,"REPLACE INTO outbox(operation,module,thread,body,created,state)"
    " VALUES('floor-present-pending',1,'other','Replacement',1,0)",NULL,NULL,NULL));
  CHECK(!SDL_SetClipboardText("unchanged"));
  document_copy(app,&p->reader.doc,0);
  char *clipboard=SDL_GetClipboardText();
  CHECK(clipboard && !strcmp(clipboard,"unchanged"));
  SDL_free(clipboard);
  CHECK(render_frame(app,NULL)==0);
  CHECK(!p->reader.text && !p->pending_n && !app->ghost.view.pending_n && !app->ghost.view.rows.pending_n);
  CHECK(!sqlite3_exec(writer,"DELETE FROM outbox WHERE operation='floor-present-pending'",NULL,NULL,NULL));
  app->slide=0;
  prepare_rows(app);
  /* The later frame-loop fixture starts with its own zero presents. */
  presents=prior_presents;
}

static int floor_deny_entries(void *unused,int action,const char *table,const char *column,
                              const char *db,const char *trigger)
{
  (void)unused; (void)column; (void)db; (void)trigger;
  return action==SQLITE_READ && table && !strcmp(table,"entries") ? SQLITE_DENY : SQLITE_OK;
}

static void floor_failed_refill(App *app)
{
  Pane *p=app->pane;
  CHECK(p->win_n>0);
  p->lv.pos=rf_list_y(&p->lv,p->count/2,CHAT_ESTIMATE);
  CHECK(sqlite3_set_authorizer(app->store.db,floor_deny_entries,NULL)==SQLITE_OK);
  prepare_rows(app);
  CHECK(p->notice && !strcmp(p->notice,"Local database error"));
  CHECK(!p->win_n && !p->documents[0].serial);
  /* A stable read failure withholds the snapshot without scheduling another
   * frame on its own. Once reads work, the next preparation recovers. */
  CHECK(!floor_frame_authority(app) && !p->win_n && !p->documents[0].serial);
  CHECK(sqlite3_set_authorizer(app->store.db,NULL,NULL)==SQLITE_OK);
  prepare_rows(app);
  CHECK(p->win_n>0 && p->documents[0].serial);
}

/* Compare the batch to the single-card path on real layout, with a
 * foreign owner, an authorization gap, an image slot and byte boundaries. */
static void floor_preview_limits(App *app,sqlite3 *writer)
{
  CHECK(!sqlite3_exec(writer,
    "BEGIN; DELETE FROM entry_meta WHERE module=2 AND thread='pi-0001';"
    "INSERT INTO noc_transcripts VALUES('pi-0001','',0,2);"
    "INSERT INTO documents VALUES"
    "(2,'pi-0001','000720','',0,'rf-md-1','desc:2',1,'',0,'## 観測 é 👩🏽‍🔬\n\n```\n'"
    "||'sample marker | stations 1, 2, 3, 4, 5, 6 | source: observatory survey' || '\n```','[]','',''),"
    "(2,'pi-0001','000720','',1,'rf-md-1','desc:2',1,'',0,NULL,'[]','',''),"
    "(2,'pi-0001','000720','',2,'rf-md-1','desc:3',1,'',0,'wrong tier','[]','',''),"
    "(2,'pi-0001','000720','',3,'rf-md-1','desc:2',1,'',0,'past the gap','[]','',''),"
    "(2,'root-0001','000720','',0,'rf-md-1','desc:2',1,'',0,'wrong owner','[]','',''),"
    "(2,'pi-0001','000719','',0,'rf-md-1','desc:2',1,'',0,'é'||replace(hex(zeroblob(2730)),'00','日'),'[]','',''),"
    "(2,'pi-0001','000718','',0,'rf-md-1','desc:2',1,'',0,replace(hex(zeroblob(2730)),'00','日')||'abc','[]','',''),"
    "(2,'pi-0001','000717','',0,'rf-md-1','desc:2',1,'',0,replace(hex(zeroblob(2730)),'00','日'),'[]','',''),"
    "(2,'pi-0001','000717','',1,'rf-md-1','desc:2',1,'',0,'最終','[]','',''),"
    "(2,'pi-0001','000716','private',0,'rf-md-1','desc:2',1,'',0,'wrong box','[]','',''),"
    "(2,'pi-0001','000716','',0,'other','desc:2',1,'',0,'wrong profile','[]','',''); COMMIT;",NULL,NULL,NULL));
  Pane *p=app->pane;
  refresh_visible_detail(app);
  prepare_rows(app);
  for (int i=0;i<5;i++) {
    char id[16];
    snprintf(id,sizeof id,"%06d",720-i);
    int slot=floor_doc_slot(p,id);
    CHECK(slot>=0);
    RFEntry *e=p->win_entries+slot;
    RFMarkdown *batched=p->documents+slot, reference={0};
    CHECK(entry_document_at(app,&reference,e,e->text,p->thread,id,batched->width,1));
    CHECK(rf_md_same_source(batched,&reference) && batched->rows==reference.rows && batched->count==reference.count);
    for (int j=0;j<reference.count;j++) {
      RFMarkdownRun *actual=batched->runs+j,*expected=reference.runs+j;
      CHECK(actual->row==expected->row && actual->x==expected->x && actual->w==expected->w &&
            actual->n==expected->n && (!actual->n || !memcmp(actual->text,expected->text,(size_t)actual->n)));
    }
    if (i==0) {
      const char *image=rf_md_copy(batched,2),*code=rf_md_copy(batched,1);
      CHECK(batched->nblocks==3 && image && !strcmp(image,"[Image]"));
      CHECK(code && strstr(code,"observatory survey") && rf_md_pan(batched,1,35));
      prepare_rows(app);
      CHECK(batched->blocks[1].pan==35 && rf_md_copy(batched,1)==code);
    }
    if (i==1) {
      const char *text=rf_md_copy(batched,0);
      CHECK(text && strlen(text)==8192 && strlen(e->text)==3071);
    }
    if (i==2 || i==3) CHECK(batched->incomplete && !rf_md_copy(batched,0));
    if (i==4) CHECK(e->doc_state==RF_DOC_STALE && !strcmp(rf_md_copy(batched,0),"Short"));
    rf_markdown_clear(&reference);
  }
}

/* Jump across an estimated band into short cards. Resolving their heights
 * may expose an additional newer row beyond the first fetched page. */
static void floor_short_jumps(App *app)
{
  CHECK(!sqlite3_exec(app->store.db,
    "INSERT INTO noc_transcripts VALUES('short-jump','',0,2);"
    "WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<299) "
    "INSERT INTO entries(module,thread,id,time,body,author,card,occurred_ms) "
    "SELECT 2,'short-jump',printf('%06d',i),i,'','Tester','prompt',1700000000000+6000*i FROM n;"
    "INSERT INTO documents SELECT 2,thread,id,'',0,'rf-md-1','desc:2',1,'',0,"
    "CASE WHEN time%29<8 THEN 'A long card ' || replace(hex(zeroblob(160)), '00', printf('long line %d ',time)) "
    "ELSE '' END,'[]','','' FROM entries WHERE thread='short-jump'",NULL,NULL,NULL));
  SDL_SetWindowSize(app->window,320,688);
  layout_surface(app,320,688,0);
  Pane *p=app->pane;
  strcpy(p->thread,"short-jump");
  rf_list_reset(&p->lv);
  refresh_detail(app);
  RowCtx rc={.app=app};
  RFListModel model=make_model(&rc);
  int area=area_height(app);
  rf_list_scroll_to(&p->lv,&model,area,INT_MAX);
  prepare_rows(app);
  const long targets[]={28,10,0};
  for (size_t i=0;i<SDL_arraysize(targets);i++) {
    long row=targets[i];
    int inset=row ? 27 : 0;
    rf_list_scroll_to(&p->lv,&model,area,rf_list_y(&p->lv,row,CHAT_ESTIMATE)+inset);
    prepare_rows(app);
    CHECK(p->lv.pos==rf_list_y(&p->lv,row,CHAT_ESTIMATE)+inset);
    RFRange visible=rf_list_range(&p->lv,area,CHAT_ESTIMATE,total_rows(app));
    CHECK((long)visible.first>=p->lv.first && (long)visible.end<=p->lv.first+p->lv.measured);
  }
  rf_list_scroll_to(&p->lv,&model,area,INT_MAX);
  prepare_rows(app);
  CHECK(p->lv.pos==rf_list_max(&p->lv,&model,area));
}

#include "floor_churn_test.h"

static void check_floor_load(int profile)
{
  App *app=calloc(1,sizeof *app);
  CHECK(app);
  CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)==0);
  app->window=SDL_CreateWindow("FLOOR load",0,0,320,568,SDL_WINDOW_HIDDEN);
  CHECK(app->window);
  app->renderer=SDL_CreateRenderer(app->window,-1,SDL_RENDERER_SOFTWARE);
  CHECK(app->renderer);
  char path[]="build/floor-load-XXXXXX";
  int fd=mkstemp(path);
  CHECK(fd>=0 && !close(fd));
  CHECK(rf_store_open(&app->store,path)==SQLITE_OK);
  floor_fixture(&app->store);
  sqlite3 *writer=NULL;
  CHECK(sqlite3_open_v2(path,&writer,SQLITE_OPEN_READWRITE,NULL)==SQLITE_OK);
  app->theme=&rf_after_hours;
  app->networked=1;
  app->pane=&app->panes[HOME];
  layout_surface(app,320,568,20);
  FloorWork work={0};
  CHECK(!sqlite3_trace_v2(app->store.db,SQLITE_TRACE_STMT | SQLITE_TRACE_PROFILE,floor_trace,&work));
  RFEntry deep[8];
  for (int newest=0;newest<=1;newest++) {
    size_t count=0;
    CHECK(rf_store_entries_ordered(&app->store,RF_FLOOR,"root-0001",1800,deep,8,&count,newest)==SQLITE_OK);
    CHECK(count==8 && !strcmp(deep[0].id,newest ? "002701" : "000899"));
    CHECK(work.entry_page_steps>0);
    if (profile) printf("Deep FLOOR page (%s): %d query VM steps\n",newest ? "newest" : "oldest",work.entry_page_steps);
    else CHECK(work.entry_page_steps<15000);
  }
  activate_control(app,ELEM_FLOOR);
  CHECK(app->pane->count==4 && work.sessions==1);
  work.sessions=0;
  Uint64 start=SDL_GetPerformanceCounter();
  activate_control(app,ELEM_ROWS+1);
  double list_open=floor_elapsed(start);
  CHECK(app->leaf==WORKSPACE_DEPTH && app->pane->count==800);
  sessions_rebuild(app);
  if (profile) printf("FLOOR list open: %.2f ms; first open + identical refresh: %u scans\n",list_open,work.sessions);
  else CHECK(work.sessions==1);
  app->pane->q.scope=RF_SCOPE_ALL;
  sessions_rebuild(app);
  CHECK(app->pane->count==1600);
  app->pane->q.scope=RF_SCOPE_MANAGED;
  sessions_rebuild(app);
  CHECK(app->pane->count==800);
  CHECK(!sqlite3_exec(app->store.db,"UPDATE requests SET goal='Changed title' WHERE id='request-0001'",NULL,NULL,NULL));
  sessions_rebuild(app);
  int index=-1;
  for (int i=0;i<app->pane->count;i++) if (!strcmp(app->pane->smodel.units[i].key,"request-0001")) index=i;
  CHECK(index>0 && !strcmp(app->pane->smodel.units[index].title,"Changed title"));
  CHECK(!sqlite3_exec(writer,"UPDATE requests SET goal='Worker title' WHERE id='request-0001'",NULL,NULL,NULL));
  sessions_rebuild(app);
  CHECK(!strcmp(app->pane->smodel.units[index].title,"Worker title"));
  if (profile) {
    double sum=0,worst=0;
    app->slide=app->entering=0;
    for (int frame=0;frame<30;frame++) {
      app->pane->lv.pos=index*row_height(app)+frame*27;
      start=SDL_GetPerformanceCounter();
      prepare_rows(app);
      draw(app);
      double elapsed=floor_elapsed(start);
      sum+=elapsed;
      if (elapsed>worst) worst=elapsed;
    }
    printf("FLOOR list 30 frames: %.2f ms mean, %.2f ms worst including draw\n",sum/30,worst);
  }
  app->pane->lv.pos=index*row_height(app);
  double list_pos=app->pane->lv.pos;
  FloorWork before=work;
  start=SDL_GetPerformanceCounter();
  activate_control(app,ELEM_ROWS+index);
  prepare_rows(app);
  double open=floor_elapsed(start);
  Pane *pane=app->pane;
  CHECK(app->leaf==CHAT_DEPTH && !strcmp(pane->thread,"root-0001") && pane->count==2400);
  int k=floor_doc_slot(pane,"003599");
  CHECK(k>=0 && pane->documents[k].has_pieces && pane->documents[k].nblocks>=2 && pane->documents[k].blocks[1].code);
  if (profile==2) {
    app->slide=app->entering=0;
    floor_churn(app,writer,&work,1);
    goto cleanup;
  }
  if (profile) printf("Goal open + first prepare: %.2f ms, %u docs queries, %u full body reads, %d rows\n",
                      open,work.documents-before.documents,work.bodies-before.bodies,pane->win_n);
  else {
    CHECK(pane->win_n<=area_height(app)/CHAT_ESTIMATE+2);
    RFRange visible=rf_list_range(&pane->lv,area_height(app),CHAT_ESTIMATE,total_rows(app));
    CHECK((long)visible.first>=pane->lv.first && (long)visible.end==pane->count);
    CHECK(work.bodies==before.bodies);
    CHECK(work.documents-before.documents<=2);
    /* A warm frame neither rereads pieces nor relays out a preview. */
    FloorWork warmed=work;
    unsigned serial=pane->documents[k].serial;
    prepare_rows(app);
    CHECK(work.documents==warmed.documents && work.bodies==warmed.bodies && pane->documents[k].serial==serial);
    floor_before_present(app,writer);
    floor_release_other_link(app,writer);
    work.redact_during_refill=writer;
    /* Just above the tight window, so the refill still overlaps 003599. */
    pane->lv.pos=rf_list_y(&pane->lv,pane->lv.first,CHAT_ESTIMATE)-1;
    prepare_rows(app);
    k=floor_doc_slot(pane,"003599");
    CHECK(!work.redact_during_refill && k>=0 && pane->win_entries[k].redacted && !pane->documents[k].serial);
    RFStore external={writer};
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"root-0001","003599",0,0,"","","",0,"","")==SQLITE_OK);
    refresh_visible_detail(app);
    rf_list_reset(&pane->lv);
    pane->lv.pos=rf_list_y(&pane->lv,pane->count,CHAT_ESTIMATE)-area_height(app);
    prepare_rows(app);
  }
  app->slide=app->entering=0;
  if (!profile) floor_churn(app,writer,&work,0);
  before=work;
  floor_scroll_profile(app,&work,profile,"Single-session scroll");
  if (profile) printf("  %u docs queries, %u full body reads\n",work.documents-before.documents,work.bodies-before.bodies);
  else {
    CHECK(work.pages>before.pages && work.documents-before.documents<=2*(work.pages-before.pages));
    floor_cached_authority(app,writer);
    floor_tap_across_commit(app,writer);
    RFReading middle={.id="001801"};
    CHECK(restore_reading(app,&middle));
    floor_overlap(app,NULL);
    floor_overlap(app,writer);
  }
  if (!profile) CHECK(!sqlite3_exec(writer,
    "BEGIN; INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,'child-0001',id,time,author,'Child literal',card,occurred_ms FROM entries "
    "WHERE module=2 AND thread='root-0001' AND id='003599';"
    "INSERT INTO documents VALUES(2,'child-0001','003599','',0,'rf-md-1','desc:3',1,'',0,"
    "'Separate child document','[]','',''); COMMIT;",NULL,NULL,NULL));
  pane->tier=3;
  pane->lead_only=0; /* Explicit All Agents phase. */
  rf_list_reset(&pane->lv);
  refresh_visible_detail(app);
  pane->lv.pos=rf_list_y(&pane->lv,pane->count,86)-area_height(app);
  start=SDL_GetPerformanceCounter();
  prepare_rows(app);
  if (profile) printf("Grouped first prepare: %.2f ms\n",floor_elapsed(start));
  CHECK(pane->count<3600 && pane->count>3400);
  k=floor_doc_slot(pane,"child-0001/003600");
  CHECK(k>=0 && !strcmp(pane->win_entries[k].origin,"child-0001"));
  const char *child_text=rf_md_copy(pane->documents+k,0);
  CHECK(child_text && strstr(child_text,"Card 003600"));
  if (!profile) {
    int local=floor_doc_slot(pane,"003599"), child=floor_doc_slot(pane,"child-0001/003599");
    CHECK(local>=0 && child>=0);
    const char *same_id_root=rf_md_copy(pane->documents+local,0);
    const char *same_id_child=rf_md_copy(pane->documents+child,0);
    CHECK(same_id_root && strstr(same_id_root,"Card 003599") &&
          same_id_child && !strcmp(same_id_child,"Separate child document"));
  }
  before=work;
  floor_scroll_profile(app,&work,profile,"Grouped scroll");
  if (profile) printf("  %u docs queries, %u full body reads\n",work.documents-before.documents,work.bodies-before.bodies);
  else {
    CHECK(work.pages>before.pages && work.documents-before.documents<=2*(work.pages-before.pages));
    RFReading grouped_root={.id="003599"};
    CHECK(restore_reading(app,&grouped_root));
    long root=reading_position(app,grouped_root.id);
    CHECK(root>=0);
    activate_control(app,ELEM_ROWS+(int)root);
    CHECK(pane->reader.text && !strcmp(pane->reader.source,"root-0001"));
    refresh_visible_detail(app);
    CHECK(pane->reader.text);
    reader_close(&pane->reader);
    RFReading last_child={.id="child-0001/003600"};
    CHECK(restore_reading(app,&last_child));
    long child=reading_position(app,last_child.id);
    CHECK(child>=0);
    activate_control(app,ELEM_ROWS+(int)child);
    CHECK(pane->reader.text && !strcmp(pane->reader.source,"child-0001"));
    reader_scroll(&pane->reader,app->width,app->height,0);
    unsigned serial=pane->reader.doc.serial;
    refresh_visible_detail(app);
    CHECK(pane->reader.text && pane->reader.doc.serial!=serial);
    const char *refreshed=rf_md_copy(&pane->reader.doc,0);
    CHECK(pane->reader.doc.rows && refreshed && strstr(refreshed,"Card 003600"));
    CHECK(!sqlite3_exec(writer,"UPDATE documents SET markdown='Edited child only' WHERE owner='child-0001' "
                               "AND id='003600' AND slot=1",NULL,NULL,NULL));
    refresh_visible_detail(app);
    const char *edited=rf_md_copy(&pane->reader.doc,1);
    CHECK(edited && !strcmp(edited,"Edited child only"));
    pane->tier=2;
    refresh_visible_detail(app);
    CHECK(!pane->reader.text);
    pane->tier=3;
    refresh_visible_detail(app);
    CHECK(restore_reading(app,&last_child));
    activate_control(app,ELEM_ROWS+(int)child);
    CHECK(pane->reader.text && !strcmp(pane->reader.source,"child-0001"));
    RFStore external={writer};
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"child-0001","003600",0,1,"","","",0,"","")==SQLITE_OK);
    refresh_visible_detail(app);
    CHECK(!pane->reader.text);
    CHECK(restore_reading(app,&last_child));
    k=floor_doc_slot(pane,last_child.id);
    CHECK(k>=0 && pane->win_entries[k].redacted && !pane->documents[k].serial);
    CHECK(!strcmp(pane->win_entries[k].text,"[Message redacted]"));
    activate_control(app,ELEM_ROWS+(int)child);
    CHECK(!pane->reader.text);
    /* A redaction committed just before input can beat the next UI refresh.
     * The cached window still looks ready, but an old tap must not re-open it. */
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"child-0001","003600",0,0,"","","",0,"","")==SQLITE_OK);
    refresh_visible_detail(app);
    CHECK(restore_reading(app,&last_child));
    k=floor_doc_slot(pane,last_child.id);
    CHECK(k>=0 && pane->documents[k].serial);
    CHECK(rf_store_entry_meta(&external,RF_FLOOR,"child-0001","003600",0,1,"","","",0,"","")==SQLITE_OK);
    activate_control(app,ELEM_ROWS+(int)child);
    CHECK(!pane->reader.text);
  }
  activate_control(app,ELEM_BACK);
  CHECK(app->leaf==WORKSPACE_DEPTH && app->pane->lv.pos==list_pos);
  app->pane->q.scope=RF_SCOPE_ALL;
  sessions_rebuild(app);
  index=-1;
  for (int i=0;i<app->pane->count;i++) if (!strcmp(app->pane->smodel.units[i].key,"pi-0001")) index=i;
  CHECK(index>=0);
  before=work;
  start=SDL_GetPerformanceCounter();
  activate_control(app,ELEM_ROWS+index);
  prepare_rows(app);
  open=floor_elapsed(start);
  pane=app->pane;
  CHECK(app->leaf==CHAT_DEPTH && !strcmp(pane->thread,"pi-0001") && pane->count==720);
  CHECK(work.bodies-before.bodies==1); /* Legacy literal still fetches the full body. */
  if (profile) printf("Pi session open + first prepare: %.2f ms, %d rows\n",open,pane->win_n);
  activate_control(app,ELEM_ROWS+719);
  CHECK(pane->reader.text && strlen(pane->reader.text)==5600);
  reader_close(&pane->reader);
  if (!profile) {
    floor_failed_refill(app);
    /* Compact redacted results need the wider same-frame refill. */
    CHECK(!sqlite3_exec(writer,"BEGIN; UPDATE entries SET card='result',body='Short' WHERE thread='pi-0001' AND time>700;"
      "INSERT INTO entry_meta(module,thread,id,redacted) SELECT module,thread,id,1 FROM entries "
      "WHERE thread='pi-0001' AND time>700; COMMIT;",NULL,NULL,NULL));
    rf_list_reset(&pane->lv);
    refresh_visible_detail(app);
    RowCtx rc={.app=app};
    RFListModel model=make_model(&rc);
    int area=area_height(app);
    rf_list_scroll_to(&pane->lv,&model,area,INT_MAX);
    prepare_rows(app);
    RFRange visible=rf_list_range(&pane->lv,area,CHAT_ESTIMATE,total_rows(app));
    CHECK(pane->win_n>area/CHAT_ESTIMATE+2 && (long)visible.first>pane->lv.first && (long)visible.end==pane->count);
    /* This unmeasured compact row is shorter than the old 80 px inset.
     * Measuring it must clamp inside the same card, not jump to its neighbor. */
    long short_row=pane->lv.first-2;
    CHECK(short_row>=700);
    pane->down=1;
    pane->lv.pos=rf_list_y(&pane->lv,short_row,CHAT_ESTIMATE)+80;
    pane->lv.drag_anchor=pane->lv.pos-14;
    prepare_rows(app);
    pane->down=0;
    CHECK(rf_list_index(&pane->lv,(int)pane->lv.pos,CHAT_ESTIMATE)==short_row);
    CHECK(pane->lv.pos==rf_list_y(&pane->lv,short_row+1,CHAT_ESTIMATE)-1);
    CHECK(pane->lv.pos-pane->lv.drag_anchor==14);
    rf_list_scroll_to(&pane->lv,&model,area,INT_MAX);
    floor_preview_limits(app,writer);
    floor_short_jumps(app);
    /* Losing the last page must not stop observing this open conversation. */
    CHECK(!sqlite3_exec(writer,"DELETE FROM entries WHERE module=2 AND thread='short-jump'",NULL,NULL,NULL));
    prepare_rows(app);
    CHECK(!pane->count && !pane->win_n);
    CHECK(rf_store_entry(&app->store,RF_FLOOR,"short-jump","new-local",301,"Tester","First new card")==SQLITE_OK);
    prepare_rows(app);
    CHECK(pane->count==1 && pane->win_n==1 && !strcmp(pane->win_entries[0].id,"new-local"));
  }
cleanup:
  chat_clear(pane);
  rf_session_clear(&app->panes[WORKSPACE_DEPTH].smodel);
  CHECK(sqlite3_close(writer)==SQLITE_OK);
  rf_store_close(&app->store);
  CHECK(!unlink(path));
  rf_ui_purge(&app->ui);
  rf_factory_clear(&app->factory);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
}
