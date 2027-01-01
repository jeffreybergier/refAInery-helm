#define SDL_MAIN_HANDLED
#ifndef RF_NOC_CLIENT
#define RF_NOC_CLIENT 1
#endif
#include <SDL.h>
#include <assert.h>
#include <unistd.h>
#include "../shared/text.h"

static unsigned measurements;
static int test_measure(const char *text,int size,int face)
{
  ++measurements;
  return rf_text_measure(text,size,face);
}

#define rf_text_measure test_measure
#define rf_noc_worker_link test_link
static int eligible;
#define rf_noc_bunk_eligible test_eligible
#define rf_noc_bunk_revoked test_revoked
#define main helm_main
#include "../shared/main.c"
#undef main
#undef rf_text_measure

// @relation(RF-SWT-BUNK-UI, scope=range_start, role=Test)
static int revoked, pushes;
static char address[RF_URL_SIZE];
static const char *incoming;

void test_link(RFNocWorker *worker,const RFRoute *route)
{
  assert(!worker && !route); /* No interactive transport request. */
}

int test_eligible(const RFNocWorker *worker)
{
  assert(!worker);
  return eligible;
}

int test_revoked(RFNocWorker *worker)
{
  assert(!worker);
  return revoked;
}

static int history_read(char *url,int size)
{
  if (!incoming) return 0;
  assert((int)strlen(incoming)<size);
  strcpy(url,incoming);
  incoming=NULL;
  return 1;
}

static void history_write(const char *url,int replace)
{
  strcpy(address,url);
  if (!replace) ++pushes;
}

#define F "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
#define G "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeef"
#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define C "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define D "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define E "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"

static void sql(App *a,const char *s)
{
  assert(sqlite3_exec(a->store.db,s,NULL,NULL,NULL)==SQLITE_OK);
}

static void fixture(App *a)
{
  sql(a,"UPDATE bunk_meta SET ready=1,stale=1,revision=1,first_day='2027-02-28',last_day='2030-02-28',zone='Asia/Tokyo';"
    "INSERT INTO bunk_books VALUES('" A "','Personal');"
    "INSERT INTO bunk_contacts VALUES('" C "','" A "','星 花子','ホシ',1);"
    "WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<12000) "
    "INSERT INTO bunk_contacts SELECT printf('%064x',x),'" A "',"
    "CASE WHEN x<3 THEN 'Alex Lee' ELSE printf('Mori %05d',x) END,"
    "CASE WHEN x=1 THEN 'lee' WHEN x=2 THEN 'Lee' ELSE printf('mori %05d',x) END,0 FROM n;"
    "INSERT INTO bunk_contacts VALUES('" D "','" A "','桜 さくら','サクラ',0);"
    "INSERT INTO bunk_fields VALUES('" D "',0,'Name','桜 さくら'),('" D "',1,'Home','東京都'),"
    "('" D "',2,'Home','京都府\n二丁目'),('" D "',3,'Birthday','--02-29'),('" D "',4,'Skip',''),"
    "('" D "',5,'Notes',replace(hex(zeroblob(400)),'0','長い文章。')||'END');"
    "INSERT INTO bunk_calendars VALUES('" A "','Family','#e46329'),('" B "','Family','');"
    "INSERT INTO bunk_occurrences VALUES('" F "','" A "','Holiday','','2028-02-28','2028-03-01',1,0,'2028-02-28','2028-02-29','',''),"
    "('" G "','" B "','Standup','京都','2028-02-29T01:00:00Z','2028-02-29T02:00:00Z',0,1,'2028-02-29','2028-02-29','10:00','11:00'),"
    "('" E "','" B "','Standup','Tokyo','2028-02-29T04:00:00Z','2028-02-29T15:00:00Z',0,1,'2028-02-29','2028-02-29','13:00','00:00');"
    "INSERT INTO bunk_fields VALUES('" G "',0,'Title','Standup'),('" G "',1,'Start','2028-02-29 10:00'),"
    "('" E "',0,'Title','Standup'),('" E "',1,'Start','2028-02-29 13:00'),"
    "('" E "',2,'End','2028-03-01 00:00'),('" E "',3,'Calendar','Family'),"
    "('" E "',4,'All day','No'),('" E "',5,'Time zone','Asia/Tokyo'),('" E "',6,'Location','Tokyo'),"
    "('" E "',7,'Description','Morning review\n予定の確認'),('" E "',8,'URL','https://example.invalid/'),"
    "('" E "',9,'Recurrence','Weekly'),('" E "',10,'Alert','15 minutes before'),"
    "('" E "',11,'Organizer','Ada'),('" E "',12,'Attendee','Kai'),('" E "',13,'Status','Confirmed');");
}

static void shot(App *a,const char *name)
{
  a->slide=a->entering=a->strip_shift=a->panel_gap=0;
  for (int i=LIST;i<=a->leaf;i++) { a->pane=a->panes+i; prepare_rows(a); }
  for (int i=0;i<24;i++) { draw(a); if (!a->ui.next_frame) break; }
  if (getenv("BUNK_CAPTURE")) {
    char path[160];
    snprintf(path,sizeof path,"build/ui-%s-%dx%d-%s.bmp",name,a->viewport_w,a->viewport_h,
      a->theme==&rf_cleanroom ? "light" : "dark");
    SDL_Surface *s=SDL_CreateRGBSurfaceWithFormat(0,a->viewport_w,a->viewport_h,32,SDL_PIXELFORMAT_ARGB8888);
    assert(s && !SDL_RenderReadPixels(a->renderer,NULL,s->format->format,s->pixels,s->pitch));
    assert(!SDL_SaveBMP(s,path));
    SDL_FreeSurface(s);
  }
}

static void tap(App *a,int id)
{
  activate_control(a,id);
  prepare_rows(a);
}

static void expect(App *a,const char *url)
{
  char out[RF_URL_SIZE];
  RFRoute r;
  assert(navigation_url(a->pane,out) && !strcmp(out,url));
  assert(rf_route_parse(out,&r) && rf_route_format(&r,out) && !strcmp(out,url));
}

static void history(App *a)
{
  a->navigation.read=history_read;
  a->navigation.write=history_write;
  incoming="/bunk/calendar/2028-02-29";
  navigation_tick(a);
  expect(a,"/bunk/calendar/2028-02-29");
  int count=pushes;
  assert(a->pane->lv.pos==BUNK_AGENDA_ROW_H);
  a->pane->lv.pos=0; prepare_rows(a); navigation_tick(a);
  assert(count==pushes && !strcmp(address,"/bunk/calendar/2028-02-28"));
  a->pane->lv.pos=BUNK_AGENDA_ROW_H+12; prepare_rows(a); navigation_tick(a);
  assert(count==pushes && !strcmp(address,"/bunk/calendar/2028-02-29"));
  tap(a,ELEM_ROWS+2); navigation_tick(a);
  assert(pushes==count+1 && !strcmp(address,"/bunk/occurrences/" G));
  incoming="/bunk/calendar/2028-02-29"; navigation_tick(a);
  assert(a->pane->lv.pos==BUNK_AGENDA_ROW_H+12 && !strcmp(a->pane->bunk.selected,G));
  incoming="/bunk/occurrences/" G; navigation_tick(a);
  expect(a,"/bunk/occurrences/" G);
  assert(a->pane->count==4 && pushes==count+1);
  assert(!strcmp(bunk_heading(&a->pane->bunk),"Standup"));
  assert(!strcmp(a->pane->bunk.date,"2028-02-29"));
  assert(a->panes[WORKSPACE_DEPTH].lv.pos==BUNK_AGENDA_ROW_H+12);
  tap(a,ELEM_BACK); expect(a,"/bunk/calendar/2028-02-29");
  incoming="/bunk/occurrences/" E; navigation_tick(a);
  assert(a->pane->count==0 && a->pane->bunk.message);
  incoming="/bunk/contacts/bad"; navigation_tick(a);
  assert(!a->leaf && a->pane->notice);
  a->navigation.read=NULL;
}

static void agenda_motion(App *a)
{
  Pane *p=a->pane;
  BunkView *v=&p->bunk;
  BunkAgenda *g=&v->agenda;
  int h=bunk_height(v);
  a->animate_feedback=1;
  bunk_select(a,(RFCivil){2028,2,28}); prepare_rows(a);
  assert(g->moving && g->marking && animating(a));
  bunk_agenda_tick(a,p,g->started+60); prepare_rows(a);
  assert(p->lv.pos>0 && p->lv.pos<h && g->marker.x!=g->target.x);
  expect(a,"/bunk/calendar/2028-02-28");
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  assert(g->moving && g->to==h);
  bunk_agenda_tick(a,p,g->started+310); prepare_rows(a);
  assert(!g->moving && !g->marking && p->lv.pos==h);
  /* The first event stays put initially as a new empty stop slides in above it. */
  bunk_select(a,(RFCivil){2028,2,28}); prepare_rows(a);
  bunk_agenda_tick(a,p,g->started+310); prepare_rows(a);
  bunk_select(a,(RFCivil){2028,2,27}); prepare_rows(a);
  assert(g->moving && p->lv.pos==BUNK_EMPTY_H);
  bunk_agenda_tick(a,p,g->started+310); prepare_rows(a);
  assert(!p->lv.pos && p->count==5);
  bunk_select(a,(RFCivil){2028,2,28}); prepare_rows(a);
  assert(g->moving && g->to==BUNK_EMPTY_H);
  bunk_agenda_tick(a,p,g->started+310); prepare_rows(a);
  assert(!p->lv.pos && p->count==4);
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  bunk_agenda_tick(a,p,g->started+310); prepare_rows(a);
  bunk_select(a,(RFCivil){2028,2,28}); prepare_rows(a);
  bunk_agenda_tick(a,p,g->started+10);
  int y=list_top(a)+32;
  pointer(a,0,100,y,0);
  assert(!g->moving);
  pointer(a,1,100,y-42,0); prepare_rows(a);
  expect(a,"/bunk/calendar/2028-02-29");
  pointer(a,2,100,y-42,0);
  bunk_select(a,(RFCivil){2028,2,28}); prepare_rows(a);
  assert(!p->lv.fling && g->moving);
  if (!a->multi) {
    wheel_at(a,100,0,-3); prepare_rows(a);
    assert(!g->moving);
    expect(a,"/bunk/calendar/2028-02-29");
  }
  a->animate_feedback=0;
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  assert(!g->moving && !g->marking && p->lv.pos==h);
}

static void contact_sort(App *a)
{
  /* Check the planner with realistic statistics. SQLite counts even a
   * partial in-memory ORDER BY sort. */
  sql(a,"ANALYZE");
  sqlite3_stmt *q=bunk_query(a,"SELECT p.id FROM bunk_contacts p "
    "JOIN bunk_books b ON b.id=p.parent" BUNK_NAMES " LIMIT 64 OFFSET 11000",NULL);
  assert(q);
  int n=0,rc;
  while ((rc=sqlite3_step(q))==SQLITE_ROW) ++n;
  assert(rc==SQLITE_DONE && n==64);
  assert(!sqlite3_stmt_status(q,SQLITE_STMTSTATUS_SORT,0));
  sqlite3_finalize(q);
}

static int trace_statement(unsigned kind,void *ctx,void *statement,void *text)
{
  (void)kind; (void)statement; (void)text;
  ++*(unsigned *)ctx;
  return 0;
}

static void poll(App *a)
{
  BunkMeta meta;
  sqlite3_finalize(bunk_poll(a,&meta));
}

static unsigned scroll_frame(App *a)
{
  unsigned statements=0;
  assert(sqlite3_trace_v2(a->store.db,SQLITE_TRACE_STMT,trace_statement,&statements)==SQLITE_OK);
  ++a->pane->lv.pos;
  a->dirty=1;
  assert(advance(a,0)==1);
  assert(sqlite3_trace_v2(a->store.db,0,NULL,NULL)==SQLITE_OK);
  return statements;
}

static void exercise(int w,int h)
{
  App *a=calloc(1,sizeof *a);
  assert(a);
  a->pane=a->panes; a->networked=1;
  a->window=SDL_CreateWindow("BUNK",0,0,w,h,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  char file[]="build/bunk-view.XXXXXX";
  int wal=w==390;
  if (wal) {
    int fd=mkstemp(file);
    assert(fd>=0 && !close(fd));
  }
  assert(a->renderer && !rf_store_open(&a->store,wal ? file : ":memory:"));
  a->theme=&rf_after_hours; layout(a,a->window);
  a->sync.mess.state=RF_OFFLINE;
  fixture(a);
  contact_sort(a);
  SDL_Event key={.type=SDL_KEYDOWN};
  key.key.keysym.sym=SDLK_4;
  eligible=0;
  assert(room_count(a)==3);
  SDL_Rect last=card_box(a,2);
  assert(hit(a,last.x+3,last.y+last.h-4)==ELEM_REC);
  input(a,a->window,&key);
  assert(a->pane->screen==HOME);
  RFRoute blocked;
  assert(rf_route_parse("/bunk/contacts/" D,&blocked) && navigation_start(a,&blocked)<0);
  assert(a->pane->screen==HOME && bunk_denied(a));
  eligible=1;
  for (int i=0;i<2;i++) {
    a->theme=i ? &rf_cleanroom : &rf_after_hours;
    shot(a,"home");
    SDL_Rect box=card_box(a,3);
    assert(box.y+box.h<=h && box.y>=card_box(a,2).y+card_box(a,2).h);
    assert(hit(a,box.x+3,box.y+4)==ELEM_BUNK);
  }
  input(a,a->window,&key);
  expect(a,"/bunk");
  assert(a->pane->count==2);
  shot(a,"menu");
  a->animate_feedback=1;
  pointer(a,0,32,NAV_BAR_H+22,0); pointer(a,2,32,NAV_BAR_H+22,0);
  prepare_rows(a); expect(a,"/bunk/contacts");
  Pane *list=a->pane;
  if (!a->multi) {
    assert(a->leaf==WORKSPACE_DEPTH && a->dir==1 && a->ghost.view.depth==LIST);
    /* A slow initial contacts query cannot consume the push animation. */
    Uint32 ready=a->enter_started+500;
    advance_effects(a,ready);
    assert(a->slide==RF_PUSH_PHASES && pane_x(a,a->leaf)==w);
    advance_effects(a,ready+80);
    assert(a->slide>0 && a->slide<RF_PUSH_PHASES);
    draw(a);
  }
  a->animate_feedback=0;
  assert(list->count==12002 && list->bunk.n<=64);
  assert(footer_top(a)==a->height);
  assert(!*list->bunk.date && !strcmp(bunk_heading(&list->bunk),"Contacts"));
  assert(!strcmp(list->bunk.rows[0].id,C));
  assert(!strcmp(list->bunk.rows[1].title,list->bunk.rows[2].title));
  assert(strcmp(list->bunk.rows[1].id,list->bunk.rows[2].id)<0);
  shot(a,"contacts");
  unsigned contacts_sql=scroll_frame(a);
  if (getenv("BUNK_PROFILE")) printf("contacts scroll: %u statements/frame\n",contacts_sql);
  assert(contacts_sql==1);
  list->lv.pos=700*RF_CELL_HEIGHT+9;
  prepare_rows(a);
  char anchor[65]; strcpy(anchor,bunk_at(&list->bunk,700)->id);
  const char *publish="BEGIN; INSERT INTO bunk_contacts VALUES('" F "','" A "','Alan','alan',0); "
    "UPDATE bunk_meta SET revision=revision+1; COMMIT;";
  if (wal) {
    /* Force a page miss when the worker has committed a new ordering, but
     * the frame is still preparing against the previous publication. */
    sqlite3 *writer=NULL;
    assert(sqlite3_open(file,&writer)==SQLITE_OK);
    BunkMeta observed;
    sqlite3_stmt *snapshot=bunk_poll(a,&observed);
    assert(snapshot && observed.revision==1);
    assert(sqlite3_exec(writer,publish,NULL,NULL,NULL)==SQLITE_OK);
    list->lv.pos=900*RF_CELL_HEIGHT;
    bunk_prepare_observed(a,observed);
    list->lv.pos=700*RF_CELL_HEIGHT+9;
    bunk_prepare_observed(a,observed);
    assert(!strcmp(anchor,bunk_at(&list->bunk,700)->id));
    assert(sqlite3_finalize(snapshot)==SQLITE_OK && sqlite3_close(writer)==SQLITE_OK);
  } else sql(a,publish);
  list->pressed=ELEM_ROWS+700;
  assert(advance(a,0)==1);
  assert(!list->pressed && list->lv.pos==701*RF_CELL_HEIGHT+9);
  assert(!strcmp(anchor,bunk_at(&list->bunk,701)->id));
  sql(a,"DELETE FROM bunk_contacts WHERE id='" F "'; UPDATE bunk_meta SET revision=revision+1");
  prepare_rows(a);
  tap(a,BUNK_INDEX);
  assert(list->count==4);
  tap(a,ELEM_ROWS+3);
  assert(list->lv.pos>600000);
  double pos=list->lv.pos;
  sql(a,"WITH RECURSIVE n(i) AS (VALUES(10) UNION ALL SELECT i+1 FROM n WHERE i<39) "
    "INSERT INTO bunk_fields SELECT '" D "',i,printf('Note %02d',i),"
    "printf('Assigned to synthetic station %03d for the evening watch.',i*7) FROM n;");
  unsigned before_measure=measurements;
  Uint64 began=SDL_GetPerformanceCounter();
  tap(a,ELEM_ROWS+12001); expect(a,"/bunk/contacts/" D);
  double contact_ms=1000.0*(SDL_GetPerformanceCounter()-began)/SDL_GetPerformanceFrequency();
  unsigned card_measurements=measurements-before_measure;
  if (getenv("BUNK_PROFILE")) printf("card open: %.3f ms, %u measurements\n",contact_ms,card_measurements);
  assert(card_measurements<=1200);
  assert(a->pane->bunk.lines[a->pane->count-1].ordinal==39);
  assert(!strcmp(bunk_heading(&a->pane->bunk),"桜 さくら"));
  assert(a->pane->count>100);
  shot(a,"contact");
  int end_of_notes=0;
  for (int i=0;i<a->pane->count;i++)
    if (a->pane->bunk.lines[i].ordinal==5 && strstr(a->pane->bunk.lines[i].text,"END")) end_of_notes=1;
  assert(end_of_notes);
  assert(hit(a,20,list_top(a)+4*28+5)==ELEM_NONE);
  assert(hit(a,a->width-30,list_top(a)+4*28+5)==ELEM_ROWS+4);
  tap(a,ELEM_ROWS+4);
  char *value=SDL_GetClipboardText();
  assert(value && !strcmp(value,"京都府\n二丁目")); SDL_free(value);
  a->animate_feedback=1;
  tap(a,ELEM_BACK); assert(a->pane==list && list->lv.pos==pos);
  assert(!a->ghost.view.lv && a->ghost.thread[0]==0);
  if (!a->multi) {
    assert(a->slide && a->dir==-1);
    advance_effects(a,a->enter_started+10);
    draw(a);
    advance_effects(a,a->enter_started+80);
    assert(a->slide>0 && a->slide<RF_SLIDE_PHASES);
    draw(a);
    advance_effects(a,a->enter_started+300);
    assert(!a->slide && list->lv.pos==pos);
  }
  a->animate_feedback=0;
  tap(a,ELEM_BACK); tap(a,ELEM_ROWS+1);
  assert(!rf_date_compare(a->pane->bunk.day,rf_date_today()));
  bunk_select(a,(RFCivil){2028,1,31}); prepare_rows(a);
  tap(a,BUNK_NEXT); expect(a,"/bunk/calendar/2028-02-29");
  assert(a->pane->count==4 && a->pane->lv.pos==BUNK_AGENDA_ROW_H);
  SDL_Rect event;
  assert(box_for(a,ELEM_ROWS+1,&event) && event.y==list_top(a)+4);
  assert(!strcmp(a->pane->bunk.rows[0].id,F) && !strcmp(a->pane->bunk.rows[1].id,F));
  int top=list_top(a);
  if (h==548) assert(list_height(a)>=230 && list_height(a)>=3*BUNK_AGENDA_ROW_H);
  shot(a,"calendar");
  a->theme=&rf_after_hours;
  shot(a,"calendar");
  a->theme=&rf_cleanroom;
  BunkView *v=&a->pane->bunk;
  bunk_select(a,(RFCivil){2028,4,30}); prepare_rows(a);
  assert(v->days==42 && list_top(a)==top && list_height(a)>=bunk_height(v));
  assert(a->pane->count==5 && a->pane->lv.pos==4*BUNK_AGENDA_ROW_H);
  assert(hit(a,120,top+12)==ELEM_NONE);
  a->pane->lv.pos+=50; prepare_rows(a); /* rubber band past the final empty day */
  expect(a,"/bunk/calendar/2028-04-30");
  a->pane->lv.pos-=50; prepare_rows(a);
  shot(a,"empty");
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  int selected=0;
  while (selected<v->days && rf_date_compare(v->grid[selected],v->day)) ++selected;
  assert(selected<v->days && v->dots[selected]==2 && v->dots[selected-1]==1 && !v->dots[selected+1]);
  assert(v->colors[selected][0].r==0xe4 && v->colors[selected][0].g==0x63);
  assert(strcmp(v->rows[1].sub,v->rows[2].sub));
  assert(!strcmp(v->rows[2].time,"10:00 – 11:00") && v->rows[2].recurring);
  agenda_motion(a);
  tap(a,BUNK_DAY+selected+1); expect(a,"/bunk/calendar/2028-03-01");
  assert(a->pane->count==5 && !v->message && !v->rows[4].id[0]);
  tap(a,ELEM_ROWS+4); expect(a,"/bunk/calendar/2028-03-01");
  bunk_select(a,(RFCivil){2028,1,1}); prepare_rows(a);
  assert(!v->rows[0].id[0] && !strcmp(v->rows[1].id,F));
  int gap=rf_list_y(&a->pane->lv,1,bunk_height(v));
  assert(gap>0 && gap<bunk_height(v));
  a->pane->lv.pos=gap+6; prepare_rows(a);
  expect(a,"/bunk/calendar/2028-02-28");
  assert(a->pane->count==4 && a->pane->lv.pos==6);
  bunk_select(a,(RFCivil){2028,3,1}); prepare_rows(a);
  tap(a,BUNK_MONTH); tap(a,BUNK_NEXT); tap(a,ELEM_ROWS+1);
  expect(a,"/bunk/calendar/2029-02-01");
  tap(a,BUNK_TODAY); assert(!rf_date_compare(v->day,rf_date_today()));
  bunk_select(a,(RFCivil){2030,3,1}); prepare_rows(a);
  assert(!strcmp(v->message,"Outside synced dates"));
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  tap(a,BUNK_WEEK); assert(a->pane->bunk.monday);
  tap(a,BUNK_CALENDARS); tap(a,BUNK_HIDE); tap(a,BUNK_DONE);
  assert(!a->pane->count && !strcmp(v->message,"All calendars hidden"));
  bunk_select(a,(RFCivil){2030,5,1}); prepare_rows(a);
  assert(!strcmp(v->message,"Outside synced dates"));
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  assert(!strcmp(v->message,"All calendars hidden"));
  tap(a,ELEM_BACK); tap(a,ELEM_ROWS+1);
  bunk_select(a,(RFCivil){2028,2,29}); prepare_rows(a);
  assert(!a->pane->count && a->pane->bunk.monday);
  tap(a,BUNK_CALENDARS); tap(a,ELEM_ROWS+1); tap(a,BUNK_DONE);
  assert(a->pane->count==2);
  tap(a,BUNK_CALENDARS); shot(a,"choices"); tap(a,BUNK_SHOW);
  /* A toggle invalidates the window before prepare, but leaves private rows
   * and cached glyphs until the next paint; revocation must scrub them now. */
  bunk_activate(a,BUNK_HIDE);
  assert(!a->pane->bunk.valid && a->pane->bunk.rows);
  revoked=1; poll(a);
  assert(!a->pane->bunk.rows && !a->pane->count);
  for (int i=0;i<RF_INK_SLOTS;i++) assert(!a->ui.cache[i].text[0]);
  revoked=0; prepare_rows(a);
  tap(a,BUNK_SHOW); tap(a,BUNK_DONE);
  tap(a,ELEM_ROWS+2); expect(a,"/bunk/occurrences/" G);
  tap(a,ELEM_BACK); tap(a,ELEM_ROWS+3); expect(a,"/bunk/occurrences/" E);
  shot(a,"event");
  assert(!strcmp(a->pane->bunk.lines[a->pane->count-1].text,"Confirmed"));
  assert(hit(a,a->width-25,list_top(a)+5)==ELEM_NONE);
  sql(a,"DELETE FROM bunk_occurrences WHERE id='" E "'; UPDATE bunk_meta SET revision=revision+1");
  prepare_rows(a); assert(!a->pane->count && a->pane->bunk.message);
  tap(a,ELEM_BACK); expect(a,"/bunk/calendar/2028-02-29");
  tap(a,BUNK_NEXT); assert(a->pane->count==4 && !a->pane->bunk.rows[3].id[0]);
  tap(a,ELEM_BACK); tap(a,ELEM_BACK);
  for (int i=0;i<RF_INK_SLOTS;i++) assert(!a->ui.cache[i].text[0]);
  tap(a,ELEM_BUNK); expect(a,"/bunk");
  if (!a->multi) {
    /* A private pop draws cached public art immediately, then resumes
     * the usual clock-driven animation. No private ghost is retained. */
    assert(a->factory.texture && a->factory.theme==a->theme);
    Uint32 cached[RF_ROOM_COUNT];
    memcpy(cached,a->factory.phase,sizeof cached);
    Uint32 now=(cached[RF_ROOM_MESS]+10)*RF_FACTORY_STEP_MS;
    a->animate_feedback=1;
    tap(a,ELEM_BACK);
    a->factory_start=a->enter_started=now-20;
    advance_effects(a,now);
    assert(!a->slide && !a->ghost.view.lv);
    draw(a);
    assert(!memcmp(a->factory.phase,cached,sizeof cached));
    advance_effects(a,now+RF_FACTORY_STEP_MS);
    draw(a);
    assert(a->factory.phase[RF_ROOM_MESS]==rf_motion_factory_phase(now+RF_FACTORY_STEP_MS));
    a->animate_feedback=0;
  } else tap(a,ELEM_BACK);
  history(a);
  sql(a,"WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<6000) "
    "INSERT INTO bunk_occurrences SELECT printf('%064x',x+50000),'" A "','Workshop','Hall',"
    "'2028-03-01T01:00:00Z','2028-03-01T02:00:00Z',0,0,'2028-03-01','2028-03-01','10:00','11:00' FROM n;"
    "UPDATE bunk_meta SET revision=revision+1");
  tap(a,ELEM_BUNK); tap(a,ELEM_ROWS+1); bunk_select(a,(RFCivil){2028,3,1}); prepare_rows(a);
  assert(a->pane->count==6003 && a->pane->bunk.n<=64);
  assert(a->pane->lv.pos==3*BUNK_AGENDA_ROW_H);
  a->pane->lv.pos=5100*BUNK_AGENDA_ROW_H+4; prepare_rows(a);
  unsigned agenda_sql=scroll_frame(a);
  if (getenv("BUNK_PROFILE")) printf("agenda scroll: %u statements/frame\n",agenda_sql);
  assert(agenda_sql==1);
  tap(a,ELEM_ROWS+5100); tap(a,ELEM_BACK);
  assert(a->pane->lv.pos==5100*BUNK_AGENDA_ROW_H+5);
  tap(a,BUNK_CALENDARS); tap(a,ELEM_ROWS+1); tap(a,BUNK_DONE);
  assert(a->pane->lv.pos==5099*BUNK_AGENDA_ROW_H+5);
  sql(a,"DELETE FROM bunk_occurrences WHERE title='Holiday'; UPDATE bunk_meta SET revision=revision+1");
  prepare_rows(a);
  assert(a->pane->lv.pos==5097*BUNK_AGENDA_ROW_H+5);
  expect(a,"/bunk/calendar/2028-03-01");
  if (a->multi) {
    a->pane=a->panes;
    tap(a,ELEM_BUNK); expect(a,"/bunk");
    assert(a->leaf==LIST && a->pane->count==2);
  } else tap(a,ELEM_BACK);
  tap(a,ELEM_BACK);
  RFRoute r;
  assert(!rf_route_parse("/bunk/contacts/private",&r));
  assert(rf_route_parse("/bunk/calendar/2027-02-29",&r) && navigation_start(a,&r)<0);
  assert(rf_route_parse("/bunk/contacts/" D,&r) && navigation_start(a,&r)==1);
  prepare_rows(a); assert(a->pane->count>100);
  sql(a,"UPDATE bunk_fields SET value='Changed' WHERE id='" D "' AND ordinal=2; UPDATE bunk_meta SET revision=revision+1");
  tap(a,ELEM_ROWS+4);
  value=SDL_GetClipboardText();
  assert(value && !strcmp(value,"京都府\n二丁目")); SDL_free(value);
  assert(!strcmp(a->pane->bunk.lines[5].text,"Changed"));
  revoked=1; a->pane->lv.fling=1;
  assert(advance(a,0)==1);
  assert(!a->pane->count && !a->pane->bunk.lines && !a->panes[WORKSPACE_DEPTH].bunk.rows);
  assert(!a->pane->bunk.meta.ready && !a->panes[WORKSPACE_DEPTH].bunk.meta.ready);
  assert(!strcmp(bunk_heading(&a->pane->bunk),"Contact"));
  for (int i=0;i<RF_INK_SLOTS;i++) assert(!a->ui.cache[i].text[0]);
  revoked=0;
  a->sync.mess.state=RF_UNAUTHORIZED; prepare_rows(a);
  assert(a->pane->count>100 && a->pane->bunk.lines);
  a->sync.mess.state=RF_OFFLINE;
  a->sync.rec.state=RF_UNAUTHORIZED; prepare_rows(a);
  assert(a->pane->count>100 && a->pane->bunk.lines);
  a->sync.rec.state=RF_OFFLINE;
#ifdef RF_HELM_MEDIA
  a->media_status.access=RF_ACCESS_REJECTED; prepare_rows(a);
  /* Media access can reject just one resource. Only a real session 401
   * reaches the shared worker's revocation signal. */
  assert(a->pane->count>100 && a->pane->bunk.lines);
  a->media_status.access=RF_ACCESS_CONFIRMED;
#endif
  sql(a,"UPDATE bunk_meta SET ready=0,failed=0"); prepare_rows(a);
  assert(!a->pane->count && !strcmp(a->pane->bunk.message,"Loading…"));
  sql(a,"UPDATE bunk_meta SET failed=1"); prepare_rows(a);
  assert(!strcmp(a->pane->bunk.message,"Data unavailable"));
  sql(a,"UPDATE bunk_meta SET ready=1,failed=0"); prepare_rows(a);
  assert(a->pane->count>100);
  sql(a,"DELETE FROM bunk_meta");
  prepare_rows(a); assert(!a->pane->count && !a->pane->bunk.lines);
  shot(a,"unavailable");
  tap(a,ELEM_BACK); tap(a,ELEM_BACK); tap(a,ELEM_BACK);
  rf_factory_clear(&a->factory); rf_ui_purge(&a->ui);
  rf_store_close(&a->store); SDL_DestroyRenderer(a->renderer); SDL_DestroyWindow(a->window); free(a);
  if (wal) assert(!unlink(file));
}

int main(void)
{
  assert(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER));
  exercise(320,320); exercise(320,480); exercise(320,548); exercise(568,320); exercise(390,844); exercise(1320,760);
  SDL_Quit();
  puts("BUNK views OK");
  return 0;
}
// @relation(RF-SWT-BUNK-UI, scope=range_end)
