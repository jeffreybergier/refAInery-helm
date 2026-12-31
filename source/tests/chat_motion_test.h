/* Connected renderer, real local outbox, no worker or network. */
static void chat_sql(App *a,const char *sql)
{
  assert(sqlite3_exec(a->store.db,sql,NULL,NULL,NULL)==SQLITE_OK);
}

static void paint_chat(App *a)
{
  rf_ui_begin(&a->ui,a->renderer,a->theme,++a->frame,50);
  View v=live_view(a);
  draw_screen(a,&v,0,-1,1);
}

static void check_chat_motion(void)
{
  App *a=calloc(1,sizeof *a);
  assert(a && !rf_store_open(&a->store,":memory:") && rf_noc_outbox_init(&a->store));
  a->width=a->viewport_w=360; a->height=640;
  a->networked=a->animate_feedback=1;
  a->window=SDL_CreateWindow("Chat motion",0,0,360,640,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  assert(a->window && a->renderer);
  a->theme=&rf_after_hours;
  a->leaf=CHAT_DEPTH;
  Pane *p=a->pane=&a->panes[CHAT_DEPTH];
  p->module=RF_MESS; p->workspace=CHAT_LIST; p->screen=DETAIL;
  strcpy(p->thread,"room");
  chat_sql(a,"INSERT INTO threads(module,id,time,title) VALUES(1,'room',1,'Chat');"
    "INSERT INTO noc_targets(module,id,provider,account,enabled) VALUES(1,'room','imessage','local',1);"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('op',1,'room','Hello',1704153600,4);"
    "INSERT INTO noc_intents(operation,provider,account) VALUES('op','imessage','local');");
  a->motion_sampled=1000;
  refresh_visible_detail(a); prepare_rows(a);
  assert(p->pending_n==1 && p->can_queue && !animating(a));
  int y=list_top(a)+p->lv.offset[1]-22;
  paint_chat(a);
  assert(a->ui.icons[RF_ICON_WARNING]);
  assert(hit(a,338,y)==ELEM_ROWS);
  activate_control(a,hit(a,338,y));
  assert(pane_layer(p) && p->win_pending[0].status==RF_FAILED);
  assert(hit(a,180,315)==ELEM_SEND_RETRY && hit(a,180,363)==ELEM_SEND_DELETE);
  activate_control(a,dismiss_id(p));
  assert(!pane_layer(p) && p->win_pending[0].status==RF_FAILED);
  assert(hit(a,350,y)==ELEM_ROWS); /* warning, outside the old bubble */
  activate_control(a,hit(a,250,y));
  activate_control(a,ELEM_SEND_RETRY);
  prepare_rows(a);
  assert(!pane_layer(p) && p->win_pending[0].status==RF_UNKNOWN && animating(a));
  assert(!rf_noc_failed_send(&a->store,RF_MESS,"room","op",1));
  activate_control(a,ELEM_ROWS);
  assert(!pane_layer(p));
  chat_sql(a,"UPDATE outbox SET state=4;");
  refresh_visible_detail(a); prepare_rows(a);
  activate_control(a,ELEM_ROWS);
  chat_sql(a,"UPDATE outbox SET state=3;");
  activate_control(a,ELEM_SEND_DELETE);
  assert(p->pending_n==1 && p->win_pending[0].status==RF_ACCEPTED);
  chat_sql(a,"UPDATE outbox SET state=4; CREATE TRIGGER reject_delete BEFORE DELETE ON noc_intents "
    "BEGIN SELECT RAISE(ABORT,'denied'); END;");
  assert(!rf_noc_failed_send(&a->store,RF_MESS,"room","op",1));
  chat_sql(a,"DROP TRIGGER reject_delete;");
  refresh_visible_detail(a); prepare_rows(a);
  assert(p->pending_n==1 && p->win_pending[0].status==RF_FAILED);
  activate_control(a,ELEM_ROWS);
  activate_control(a,ELEM_SEND_DELETE);
  /* Input is processed before the first clock sample after an idle wait. */
  a->motion_sampled=2000; advance_effects(a,2000);
  prepare_rows(a);
  assert(!p->pending_n && p->motion.closing && animating(a));
  paint_chat(a);
  chat_sql(a,"INSERT INTO noc_intents(operation,provider,account) VALUES('op','imessage','local');");
  a->motion_sampled=2300; advance_effects(a,2300);
  assert(!animating(a));
  chat_sql(a,"INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('next',1,'room','Hello',1704153600,0);");
  refresh_visible_detail(a); prepare_rows(a);
  assert(animating(a));
  int width=p->lv.bubble[0],height=p->lv.offset[1];
  RFListView scratch;
  const RFListView *shown=list_presented(a,&scratch);
  assert(rf_list_y(shown,0,CHAT_ESTIMATE)-(int)shown->pos==area_height(a));
  a->motion_sampled=2400; advance_effects(a,2400);
  paint_chat(a);
  assert(a->ui.icons[RF_ICON_HOURGLASS] && p->motion.gap>0 && p->motion.gap<area_height(a));
  assert(hit(a,190,y+p->motion.gap)==ELEM_ROWS);
  chat_sql(a,"UPDATE outbox SET state=3,echo='event';"
    "INSERT INTO entries(module,thread,id,time,author,body,from_me) VALUES(1,'room','event',1704153600,'Me','Hello',1);");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!p->pending_n && p->count==1 && p->lv.bubble[0]==width && p->lv.offset[1]==height);
  paint_chat(a);
  assert(p->documents[0].bubble.x==360-14-width-CHAT_GUTTER);
  a->motion_sampled=2490; advance_effects(a,2490);
  paint_chat(a);
  assert(p->documents[0].bubble.x>360-14-width-CHAT_GUTTER && p->documents[0].bubble.x<360-14-width);
  a->motion_sampled=2590; advance_effects(a,2590);
  paint_chat(a);
  assert(p->documents[0].bubble.x==360-14-width);
  assert(!animating(a)); /* No second entrance on receipt. */
  chat_sql(a,"INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'room','older',1,'Them','Hi');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!animating(a));
  chat_sql(a,"INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'room','new',1704153700,'Them','Hi');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(animating(a));
  a->motion_sampled=2900; advance_effects(a,2900);
  chat_sql(a,"WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<20) "
    "INSERT INTO entries(module,thread,id,time,author,body) SELECT 1,'room','old'||i,10+i,'Them','Older' FROM n;");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!animating(a) && p->lv.pos>0);
  chat_sql(a,"INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'room','end',1704153800,'Them','Hello');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(p->motion.shift>0 && !p->motion.gap && p->lv.pos>p->motion.shift);
  a->motion_sampled=3200; advance_effects(a,3200);
  p->lv.pos=100;
  chat_sql(a,"INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'room','later',1704153900,'Them','Hello');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!animating(a) && p->lv.pos==100);
  chat_clear(p);

  /* FLOOR agent rows share the same entrance and outbox action targets. */
  memset(p,0,sizeof *p);
  p->module=RF_FLOOR; p->workspace=CHAT_LIST; p->screen=DETAIL; p->session_detail=1;
  strcpy(p->thread,"agent");
  chat_sql(a,"INSERT INTO threads(module,id,time,title) VALUES(2,'agent',1,'Session');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!animating(a));
  chat_sql(a,"INSERT INTO entries(module,thread,id,time,author,body) VALUES(2,'agent','r',10,'Agent','Hello');");
  refresh_visible_detail(a); prepare_rows(a);
  assert(p->count==1 && p->motion.entering);
  a->motion_sampled=3500; advance_effects(a,3500);
  chat_sql(a,"UPDATE entries SET body='Updated' WHERE module=2;");
  refresh_visible_detail(a); prepare_rows(a);
  assert(!animating(a));
  chat_sql(a,"INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('floor',2,'agent','Reply',20,0);");
  refresh_visible_detail(a); prepare_rows(a);
  assert(p->motion.entering);
  a->motion_sampled=3800; advance_effects(a,3800);
  paint_chat(a);
  chat_sql(a,"UPDATE outbox SET state=4 WHERE operation='floor';");
  refresh_visible_detail(a); prepare_rows(a);
  a->motion_sampled=4000; advance_effects(a,4000);
  paint_chat(a);
  y=list_top(a)+p->lv.offset[2]-22;
  assert(hit(a,339,y)==ELEM_ROWS+1);
  activate_control(a,hit(a,339,y));
  assert(pane_layer(p)==PRESENT_FAILED_SEND);
  activate_control(a,ELEM_SEND_DELETE);
  prepare_rows(a);
  assert(!p->pending_n && p->motion.closing);
  chat_clear(p);
  rf_ui_purge(&a->ui);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(a->window);
  rf_store_close(&a->store);
  free(a);
}
