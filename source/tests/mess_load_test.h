/* Real MESS entry windows, with a worker-like second SQLite connection. */
static void mess_sql(RFStore *store,const char *sql)
{
  CHECK(sqlite3_exec(store->db,sql,NULL,NULL,NULL)==SQLITE_OK);
}

static int mess_statement(unsigned kind,void *context,void *stmt,void *sql)
{
  (void)kind; (void)stmt; (void)sql;
  ++*(int *)context;
  return 0;
}

static int mess_slot(const Pane *p,const char *id)
{
  for (int i=0;i<p->win_n;i++) if (!strcmp(p->win_entries[i].id,id)) return i;
  return -1;
}

static void check_mess_tap_backfill(App *app,RFStore *writer)
{
  CHECK(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER));
  app->window=SDL_CreateWindow("MESS backfill",0,0,app->width,app->height,SDL_WINDOW_HIDDEN);
  app->renderer=SDL_CreateRenderer(app->window,-1,SDL_RENDERER_SOFTWARE);
  CHECK(app->window && app->renderer);
  app->theme=&rf_after_hours;
  layout(app,app->window);
  Pane *p=app->pane;
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
  prepare_rows(app);
  draw(app);
  int slot=mess_slot(p,"m128");
  CHECK(slot>=0 && p->documents[slot].frame==app->frame);
  SDL_Rect box=p->documents[slot].box;
  int x=box.x+2,y=box.y+2,id=hit(app,x,y);
  CHECK(id>=ELEM_ROWS);
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id) && p->tap.serial);
  CHECK(rf_store_entry(writer,RF_MESS,"room","older",0,"Survey crew","Earlier note")==SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  draw(app);
  slot=mess_slot(p,"m128");
  CHECK(slot>=0 && SDL_RectEquals(&box,&p->documents[slot].box));
  CHECK(p->documents[slot].serial==p->tap.serial && hit(app,x,y)!=id);
  document_tick(app,SDL_GetTicks()+DOCUMENT_DOUBLE_MS+1);
  CHECK(p->reader.text && !strcmp(p->reader.selection,"m128"));
  reader_close(&p->reader);
  rf_ui_purge(&app->ui);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  SDL_Quit();
}

static void check_mess_load(void)
{
  char path[]="build/mess-load.XXXXXX";
  int fd=mkstemp(path);
  CHECK(fd>=0 && close(fd)==0);
  App *app=calloc(1,sizeof *app);
  RFStore writer;
  CHECK(app && !rf_store_open(&app->store,path) && !rf_store_open(&writer,path));
  app->width=360;
  app->height=640;
  Pane *p=app->pane=&app->panes[CHAT_DEPTH];
  app->leaf=CHAT_DEPTH;
  p->screen=DETAIL;
  p->module=RF_MESS;
  strcpy(p->thread,"room");
  mess_sql(&writer,
    "INSERT INTO threads(module,id,time,title,provider) VALUES(1,'room',0,'Test room','imessage');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<128) "
    "INSERT INTO entries(module,thread,id,time,author,body) "
    "SELECT 1,'room',printf('m%03d',i),1704153600,'Survey crew',printf('Field note %d',i) FROM n;"
    "INSERT INTO documents VALUES(1,'room','m128','',-1,'rf-md-1','',1,'',0,'**New** note','[]','',''),"
    "(1,'room','m128','',0,'rf-md-1','',1,'',0,'**New**','[]','',''),"
    "(1,'room','m128','',1,'rf-md-1','',1,'',0,'note','[]','',''),"
    "(1,'room','m128','',3,'rf-md-1','',1,'',0,'Ignored gap','[]','',''),"
    "(1,'other','m125','',-1,'rf-md-1','',1,'',0,'Wrong room','[]','',''),"
    "(1,'room','m125','other',-1,'rf-md-1','',1,'',0,'Wrong box','[]','',''),"
    "(1,'room','m125','',-1,'obsolete','',1,'',0,'Wrong profile','[]','','');"
    "INSERT INTO entry_meta(module,thread,id,media_kind,media_name,redacted) VALUES"
    "(1,'room','m127','sticker','sticker',0),(1,'room','m126','image','image',1);"
    "UPDATE entries SET body='sticker' WHERE id='m127';"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<17) "
    "INSERT INTO reactions(module,thread,entry,id,rkey) SELECT 1,'room','m128',printf('r%02d',i),"
    "CASE WHEN i=1 OR i=3 THEN 'tea' WHEN i=17 THEN 'ignored' ELSE 'star' END FROM n;"
    "INSERT INTO reactions(module,thread,entry,id,rkey) VALUES"
    "(1,'room','m126','r','hidden'),(1,'other','m128','r','wrong room'),(2,'room','m128','r','wrong module'),"
    "(1,'room','m125','r1','valid'),(1,'room','m125','r2',char(65,0,66)),(1,'room','m124','r','separate');"
    "INSERT INTO thread_replies(module,thread,root,id,time,author,body) "
    "VALUES(1,'room','m100','m128',1704153600,'Survey crew','Thread fallback');"
    "INSERT INTO outbox(operation,module,thread,body,created,state) "
    "VALUES('pending',1,'room','Pending note',strftime('%s','now'),4);");
  int statements=0;
  CHECK(!sqlite3_trace_v2(app->store.db,SQLITE_TRACE_STMT,mess_statement,&statements));
  open_detail(app);
  prepare_rows(app);
  CHECK(p->count==128 && p->pending_n==1 && p->win_pending[0].status==RF_FAILED);
  CHECK(p->win_first==0 && p->win_n>6);
  CHECK(p->win_entries[0].doc_state==RF_DOC_READY && !strcmp(p->win_entries[0].text,"**New** note"));
  CHECK(!strcmp(rf_md_copy(&p->documents[0],0),"Newnote"));
  CHECK(!strcmp(p->reactions[0],"tea×2 star×14"));
  CHECK(chat_art(&p->win_entries[1])==132 && !p->documents[1].serial);
  CHECK(!chat_art(&p->win_entries[2]) && !p->documents[2].serial && !*p->reactions[2]);
  CHECK(p->win_entries[3].doc_state==RF_DOC_STALE && !strcmp(p->win_entries[3].text,"Field note 125"));
  CHECK(!*p->reactions[3] && !strcmp(p->reactions[4],"separate"));
  CHECK(statements<=16);
  CHECK(p->win_n<=42);
  CHECK(!p->lv.name[0] && !p->lv.date[0]); /* Older neighbor shares day and author. */

  /* Jump just past overscan. A surviving preview keeps its layout, but
   * must not offer the old screen coordinates until the next paint. */
  const int before_n=p->win_n;
  const int before_slot=before_n-5;
  char overlap[RF_ID_SIZE];
  strcpy(overlap,p->win_entries[before_slot].id);
  unsigned serial=p->documents[before_slot].serial;
  CHECK(serial);
  p->documents[before_slot].frame=17;
  p->lv.pos=rf_list_y(&p->lv,p->lv.first-1,CHAT_ESTIMATE)+7;
  long row=rf_list_index(&p->lv,(int)p->lv.pos,CHAT_ESTIMATE);
  p->down=1;
  p->lv.drag_anchor=p->lv.pos;
  statements=0;
  prepare_rows(app);
  CHECK(p->win_first>0 && statements<=8);
  CHECK(p->lv.pos==rf_list_y(&p->lv,row,CHAT_ESTIMATE)+7 && p->lv.drag_anchor==p->lv.pos);
  int overlap_slot=mess_slot(p,overlap);
  CHECK(overlap_slot>=0 && p->documents[overlap_slot].serial==serial && !p->documents[overlap_slot].frame);
  p->down=0;

  strcpy(p->reply_root,"m100");
  open_thread(app);
  prepare_rows(app);
  CHECK(p->count==1 && !p->pending_n && !*p->reactions[0]);
  CHECK(!strcmp(rf_md_copy(&p->documents[0],0),"Newnote"));
  mess_sql(&writer,"UPDATE documents SET markdown='**Edited**' WHERE owner='room' AND id='m128' AND slot=0;");
  statements=0;
  activate_control(app,ELEM_BACK);
  prepare_rows(app);
  CHECK(!*p->view_root && p->count==128 && p->pending_n==1 && statements<=18);
  CHECK(rf_list_index(&p->lv,(int)p->lv.pos,CHAT_ESTIMATE)==row);
  CHECK((int)p->lv.pos-rf_list_y(&p->lv,row,CHAT_ESTIMATE)==7);
  RowCtx rc={.app=app};
  RFListModel model=make_model(&rc);
  rf_list_scroll_to(&p->lv,&model,area_height(app),INT_MAX);
  prepare_rows(app);
  CHECK(p->win_first==0 && !strcmp(rf_md_copy(&p->documents[0],0),"Editednote"));

  /* One shared divider; a reader moving must not move my marker or lose the tail. */
  mess_sql(&writer,"UPDATE threads SET synced_event='m128' WHERE id='room';"
    "INSERT INTO chat_flags VALUES(1,'room','m128','main','@ken','Ken',1),"
    "(1,'room','m128','main','@alex','Alex',1);");
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(p->flags[0].seen && p->flags[0].count==2 && p->lv.flags[p->count-1-p->lv.first]==24);
  activate_control(app,ELEM_FLAGS);
  CHECK(p->reader.text && strstr(p->reader.text,"Ken") && strstr(p->reader.text,"Alex"));
  reader_close(&p->reader);
  mess_sql(&writer,"UPDATE chat_flags SET event='m127' WHERE reader='@ken';");
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(p->flags[0].seen && p->flags[0].count==1 && !p->flags[1].seen && p->flags[1].count==1);
  CHECK(p->lv.pos==rf_list_max(&p->lv,&model,area_height(app)));

  /* An edit to an overlapping row invalidates reuse even before the
   * normal poll refresh. Keep its id/time but replace body and reactions. */
  overlap_slot=p->win_n-5;
  strcpy(overlap,p->win_entries[overlap_slot].id);
  serial=p->documents[overlap_slot].serial;
  char *edit=sqlite3_mprintf("UPDATE entries SET body='Committed edit' WHERE id=%Q;"
    "INSERT INTO reactions(module,thread,entry,id,rkey) VALUES(1,'room',%Q,'fresh','fresh');",overlap,overlap);
  CHECK(edit);
  mess_sql(&writer,edit);
  sqlite3_free(edit);
  p->lv.pos=rf_list_y(&p->lv,p->lv.first-1,CHAT_ESTIMATE)+7;
  prepare_rows(app);
  overlap_slot=mess_slot(p,overlap);
  CHECK(overlap_slot>=0 && p->documents[overlap_slot].serial!=serial);
  CHECK(!strcmp(rf_md_copy(&p->documents[overlap_slot],0),"Committed edit"));
  CHECK(!strcmp(p->reactions[overlap_slot],"fresh"));

  /* A real day break at the oldest measured row is still presented. */
  edit=sqlite3_mprintf("UPDATE entries SET time=time-86400 WHERE id<%Q;",p->win_entries[p->win_n-1].id);
  CHECK(edit);
  mess_sql(&writer,edit);
  sqlite3_free(edit);
  const long first=p->lv.first;
  const int window=p->win_first;
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(p->win_first==window && p->lv.first==first && p->lv.date[0] && p->lv.name[0]);
  check_mess_tap_backfill(app,&writer);

  chat_clear(p);
  rf_store_close(&writer);
  rf_store_close(&app->store);
  free(app);
  CHECK(!unlink(path));
}
