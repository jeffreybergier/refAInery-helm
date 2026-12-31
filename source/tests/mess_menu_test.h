/* Shared connected renderer with a synthetic committed catalog. */
static void check_mess_menu(void)
{
  App *a=calloc(1,sizeof *a);
  assert(a && rf_store_open(&a->store,":memory:")==SQLITE_OK);
  a->pane=a->panes;
  a->width=a->viewport_w=360; a->height=640; a->networked=1;
  assert(!sqlite3_exec(a->store.db,
    "CREATE TABLE mail_catalog(a,f,title,role); CREATE TABLE mail_pages(k,a,f,pos,old,ready,archive);"
    "CREATE TABLE mail_items(page,id,title,subtitle,ref); CREATE TABLE mail_ack(page,id,state,until);"
    "INSERT INTO mail_catalog VALUES('Work','','WORK','local'),('Work','i','Posteingang','inbox'),"
    "('Work','a','Archive','archive'),('Work','t','Trash','trash'),('Home','','Home','local'),"
    "('Home','i','Inbox','inbox'),('Other','','Other','remote'),('No','','No','local'),('No','z','Inbox','');"
    "INSERT INTO mail_counts VALUES('Work','i',17);"
    "INSERT INTO mail_pages VALUES('page','Work','i',0,0,1,0);"
    "INSERT INTO mail_items VALUES('page','id','Subject','Unread  2026-01-01  Sender','ref');",NULL,NULL,NULL));
  activate_control(a,ELEM_MESS);
  Pane *menu=a->pane;
  assert(menu->count==6);
  char url[RF_URL_SIZE];
  activate_control(a,ELEM_ROWS+1);
  assert(navigation_url(a->pane,url) && !strcmp(url,"/mess/line"));
  activate_control(a,ELEM_BACK);
  activate_control(a,ELEM_ROWS+3);
  Pane *list=a->pane;
  assert(a->leaf==2 && list->workspace==MAIL_LIST && !strcmp(list->mail.folder_name,"WORK Inbox"));
  assert(list->mail.count==1 && list->mail.rows[0].unread && !list->mail.loading);
  assert(navigation_url(list,url) && !strcmp(url,"/mess/mail/Work/i"));
  activate_control(a,ELEM_ROWS);
  assert(a->leaf==3 && a->pane->workspace==MAIL_READ && a->pane->mail.unread);
  assert(!strcmp(enqueued.account,"Work") && !strcmp(enqueued.folder,"i") && !strcmp(enqueued.key,"id"));
  assert(mail_destination(a,"archive") && mail_destination(a,"trash"));
  assert(!sqlite3_exec(a->store.db,"INSERT INTO mail_catalog VALUES('Work','b','Other','archive')",NULL,NULL,NULL));
  menu->mail.revision=1;
  mail_updates(a);
  assert(!mail_destination(a,"archive") && mail_destination(a,"trash"));
  RFMailJob job={.target=enqueued,.op=MAIL_SEEN,.seen=1,.ok=1};
  a->pane->mail.pending=job.op;
  mail_finished(a,&job);
  assert(!a->pane->mail.unread && !list->mail.rows[0].unread);
  job.op=a->pane->mail.pending=MAIL_TRASH;
  mail_finished(a,&job);
  assert(a->pane==list && !list->mail.count);
  activate_control(a,ELEM_BACK);
  assert(a->pane==menu);
  /* A read-only account may also supply a real inbox role. */
  assert(!sqlite3_exec(a->store.db,"INSERT INTO mail_catalog VALUES('Other','i','Inbox','inbox')",NULL,NULL,NULL));
  menu->mail.revision=1;
  mail_updates(a);
  assert(menu->count==7);
  activate_control(a,ELEM_ROWS+5);
  assert(a->pane->workspace==MAIL_LIST && !a->pane->mail.local && !strcmp(a->pane->mail.query.account,"Other"));
  activate_control(a,ELEM_BACK);
  activate_control(a,ELEM_ROWS+6);
  assert(a->pane->workspace==MAIL_ACCOUNTS && a->pane->mail.count==4);
  for (int i=0;i<=3;i++) { mail_cleanup(&a->panes[i].mail); free(a->panes[i].mail.rows); }
  rf_store_close(&a->store);
  free(a);
}
