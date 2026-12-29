/* Shared update/layout/draw on a 320x568 synthetic FLOOR workspace. The
 * optional profile prints wall time; regressions assert work and geometry. */
#include <unistd.h>

typedef struct {
  unsigned sessions, documents, bodies;
  int entry_page_steps;
} FloorWork;

static int floor_trace(unsigned event, void *context, void *stmt, void *sql)
{
  (void)sql;
  FloorWork *work=context;
  const char *query=sqlite3_sql(stmt);
  if (event==SQLITE_TRACE_PROFILE) {
    if (strstr(query,"LEFT JOIN entry_meta m ON m.module=e.module") && strstr(query,"LIMIT ?4 OFFSET ?3"))
      work->entry_page_steps=sqlite3_stmt_status(stmt,SQLITE_STMTSTATUS_VM_STEP,0);
    return 0;
  }
  if (strstr(query,"FROM sessions ORDER BY modified DESC")) ++work->sessions;
  if (strstr(query,"FROM documents WHERE module=")) ++work->documents;
  if (strstr(query,"SELECT e.body FROM entries")) ++work->bodies;
  return 0;
}

static void floor_fixture(RFStore *store)
{
  CHECK(!sqlite3_exec(store->db,
    "BEGIN;"
    "CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,tier INTEGER);"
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
    "INSERT INTO noc_transcripts VALUES('root-0001',2),('child-0001',3);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<3600) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,CASE WHEN i%3=0 THEN 'child-0001' ELSE 'root-0001' END,printf('%06d',i),i,"
    "'Agent',printf('Literal fallback for card %d',i),CASE WHEN i%11=0 THEN 'thinking' ELSE 'answer' END,1700000000000+60000*i FROM n;"
    "INSERT INTO documents(module,owner,id,box,slot,profile,ref,state,revision,bytes,markdown,assets,title,subtitle) "
    "SELECT 2,thread,entries.id,'',p.slot,'rf-md-1','desc:'||tier,1,'fixture',0,"
    "CASE WHEN p.slot=0 THEN printf('**Card %s**: progress report with [guide](https://example.invalid/guide).',entries.id) "
    "||CASE WHEN time%10=1 THEN replace(hex(zeroblob(1600)),'00','note ') ELSE '' END "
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

static void floor_scroll_profile(App *app, int profile, const char *label)
{
  Pane *pane=app->pane;
  double worst=0, slowest=0, sum=0;
  for (int frame=0;frame<80;frame++) {
    pane->lv.pos-=110;
    CHECK(pane->lv.pos>0);
    Uint64 start=SDL_GetPerformanceCounter();
    prepare_rows(app);
    double prepare=floor_elapsed(start);
    if (profile) draw(app);
    double elapsed=floor_elapsed(start);
    if (elapsed>worst) worst=elapsed;
    if (prepare>slowest) slowest=prepare;
    sum+=elapsed;
    RFRange visible=rf_list_range(&pane->lv,area_height(app),86,total_rows(app));
    CHECK((long)visible.first>=pane->lv.first && (long)visible.end<=pane->lv.first+pane->lv.measured);
  }
  if (profile) printf("%s 80 frames: %.2f ms mean, %.2f ms worst prepare (%.2f ms including draw)\n",
                      label,sum/80,slowest,worst);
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
  CHECK(sqlite3_set_authorizer(app->store.db,NULL,NULL)==SQLITE_OK);
  prepare_rows(app);
  CHECK(p->win_n>0 && p->documents[0].serial);
}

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
  Uint64 start=SDL_GetPerformanceCounter();
  activate_control(app,ELEM_FLOOR);
  double list_open=floor_elapsed(start);
  CHECK(app->leaf==LIST && app->pane->count==800);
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
  CHECK(app->leaf==DETAIL && !strcmp(pane->thread,"root-0001") && pane->count==2400);
  int k=floor_doc_slot(pane,"003599");
  CHECK(k>=0 && pane->documents[k].has_pieces && pane->documents[k].nblocks>=2 && pane->documents[k].blocks[1].code);
  if (profile) printf("Goal open + first prepare: %.2f ms, %u docs queries, %u full body reads, %d rows\n",
                      open,work.documents-before.documents,work.bodies-before.bodies,pane->win_n);
  else {
    CHECK(pane->win_n<=28);
    CHECK(work.bodies==before.bodies);
    CHECK(work.documents-before.documents<=2u*(unsigned)pane->win_n);
  }
  app->slide=app->entering=0;
  before=work;
  floor_scroll_profile(app,profile,"Single-session scroll");
  if (profile) printf("  %u docs queries, %u full body reads\n",work.documents-before.documents,work.bodies-before.bodies);
  else {
    CHECK(work.documents-before.documents<140);
    RFReading middle={.id="001801"};
    CHECK(restore_reading(app,&middle));
    floor_overlap(app,NULL);
    floor_overlap(app,writer);
  }
  pane->tier=3;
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
  before=work;
  floor_scroll_profile(app,profile,"Grouped scroll");
  if (profile) printf("  %u docs queries, %u full body reads\n",work.documents-before.documents,work.bodies-before.bodies);
  else {
    CHECK(work.documents-before.documents<140);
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
  CHECK(app->leaf==LIST && app->pane->lv.pos==list_pos);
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
  CHECK(app->leaf==DETAIL && !strcmp(pane->thread,"pi-0001") && pane->count==720);
  CHECK(work.bodies-before.bodies==1); /* Legacy literal still fetches the full body. */
  if (profile) printf("Pi session open + first prepare: %.2f ms, %d rows\n",open,pane->win_n);
  activate_control(app,ELEM_ROWS+719);
  CHECK(pane->reader.text && strlen(pane->reader.text)==5600);
  reader_close(&pane->reader);
  if (!profile) floor_failed_refill(app);
  chat_clear(pane);
  rf_session_clear(&app->panes[LIST].smodel);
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
