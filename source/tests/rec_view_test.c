#define SDL_MAIN_HANDLED
#ifndef RF_NOC_CLIENT
#define RF_NOC_CLIENT 1
#endif
#include <SDL.h>
#include <assert.h>
#include <unistd.h>
/* Exercise connected UI updates without starting a network client. */
static int capture_external(const char *url);
#define SDL_OpenURL capture_external
#define RF_FILE_TEST 1
#define rf_noc_worker_mail_action capture_part
#define rf_noc_worker_mail capture_mail
#define rf_noc_worker_revision synthetic_worker_revision
#define rf_noc_worker_start capture_worker_start
#define main helm_main
#include "../shared/main.c"
#undef main
#undef rf_noc_worker_start
#undef rf_noc_worker_revision
#undef rf_noc_worker_mail
#undef rf_noc_worker_mail_action
#undef SDL_OpenURL

#include "startup_cache_test.h"

static unsigned external_opens;
static int capture_external(const char *url)
{
  assert(url && !strcmp(url,"https://example.invalid/guide"));
  ++external_opens;
  return 0;
}

static unsigned published;
unsigned synthetic_worker_revision(RFNocWorker *worker)
{
  assert(!worker);
  return published;
}
/* Count shaping work, not elapsed time; still use the real Pango backend. */
static unsigned measures;
int __real_rf_text_measure(const char *text,int size,int face);
int __wrap_rf_text_measure(const char *text,int size,int face)
{
  ++measures;
  return __real_rf_text_measure(text,size,face);
}

static int handed;
RFFileResult rf_file_present(struct SDL_Window *window,const char *name,const unsigned char *bytes,size_t n,
                             int x,int y,int width,int height,int confirmed)
{
  (void)window; (void)x; (void)y;
  if (n==4) {
    assert(!confirmed && !memcmp(bytes,"\xff\xd8\xff\xd9",4));
    handed++;
    return RF_FILE_STARTED;
  }
  assert(width>0 && height>0 && !strcmp(name,"log.pdf"));
  assert(n==8 && !memcmp(bytes,"%PDF-1.4",n));
  assert(confirmed==handed++);
  return confirmed ? RF_FILE_STARTED : RF_FILE_CONFIRM;
}

static RFMailJob *opening;
int capture_part(RFNocWorker *worker,RFMailJob *job)
{
  (void)worker;
  assert(job->op==MAIL_ATTACHMENT && !opening);
  opening=job;
  return 1;
}

static void check_photo_zoom(App *a)
{
  Pane *p=a->pane;
  int x=pane_x(a,a->leaf);
  SDL_Rect box={0,NAV_BAR_H,a->width,a->height-NAV_BAR_H};
  photo_rect(&p->zoom,box,400,400);
  int w=a->viewport_w,h=a->viewport_h-a->viewport_top;
  assert(w>0 && h>0);
  SDL_Event e={.tfinger={.type=SDL_FINGERDOWN,.fingerId=4,.x=(x+a->width*.3)/w,.y=.5}};
  input(a,NULL,&e);
  e.tfinger.fingerId=5; e.tfinger.x=(x+a->width*.5)/w; input(a,NULL,&e);
  e.type=SDL_FINGERMOTION; e.tfinger.x=(x+a->width*.8)/w; input(a,NULL,&e);
  assert(p->zoom.scale>2 && p->zoom.x>0);
  e.type=SDL_FINGERUP; input(a,NULL,&e);
  e.type=SDL_FINGERMOTION; e.tfinger.fingerId=4; e.tfinger.x=(x+a->width*.1)/w; input(a,NULL,&e);
  e.type=SDL_FINGERUP; input(a,NULL,&e);
  assert(pane_layer(p)==PRESENT_PHOTO && !p->presentation.dismiss && !a->captured);
  activate_control(a,ELEM_PHOTO_FIT);
  assert(p->zoom.scale==1 && !p->zoom.x && !p->zoom.y);
  a->mouse_y=a->height/2;
  wheel_at(a,x+a->width/2,0,2);
  assert(p->zoom.scale>1);
  route_pointer(a,0,x+a->width/2,a->height/2,1);
  route_pointer(a,1,x+a->width,a->height/2,1);
  route_pointer(a,2,x+a->width,a->height/2,1);
  assert(p->zoom.x>0 && !p->presentation.dismiss);
  if (p->mail.image) activate_control(a,ELEM_PHOTO_DONE);
  else {
    activate_control(a,ELEM_PHOTO_FIT);
    route_pointer(a,0,x+a->width/2,a->height/2,0);
    route_pointer(a,1,x+a->width/2,a->height/2+80,0);
    route_pointer(a,2,x+a->width/2,a->height/2+80,0);
  }
  assert(!pane_layer(p) && p->zoom.scale<=1);
}

static RFMailQuery enqueued;
int capture_mail(RFNocWorker *worker,const RFMailQuery *query)
{
  (void)worker;
  enqueued=*query;
  return 1;
}
#define SRC "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define CHILD "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define ITEM "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define EP2 "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define SHOW "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
#define AUDIO "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
#define POD_CHILD "abababababababababababababababababababababababababababababababab"
/* Check the section boundary even when the first feed starts a new window.
 * Measure actual painted pixels: the raster may be wider than the digits. */
static int count_edge(App *a,int row,int divider)
{
  SDL_Rect rect={0,0,360,60};
  rf_fill(a->renderer,rect,a->theme->soot);
  rec_draw(a,a->pane,row,0,0,360,RF_STATE_NORMAL);
  Uint32 pixels[60][360];
  assert(!SDL_RenderReadPixels(a->renderer,&rect,SDL_PIXELFORMAT_ARGB8888,pixels,sizeof pixels[0]));
  /* Plain subscription titles and their separators start at the left inset. */
  assert(pixels[0][90]!=pixels[0][0]);
  assert((pixels[0][34]!=pixels[0][0])==(row>=2));
  assert((pixels[1][90]!=pixels[0][0])==divider);
  for (int x=320;x>=256;--x) for (int y=12;y<48;++y)
    if (pixels[y][x]!=pixels[0][0]) return x;
  return -1;
}

// @relation(RF-SWT-REC-006, RF-SWT-HELM-010, scope=line, role=Test)
static void check_collections(App *a)
{
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_sources VALUES"
    "(0,'z','Zulu',1,0,0),(0,'a','alpha',1,0,0),(0,'f','History',1,1,0),"
    "(0,'inactive','Archived',0,0,0),(0,'b','ALPHA',1,0,0)",NULL,NULL,NULL)==SQLITE_OK);
  rec_invalidate(a); prepare_rows(a);
  RFRecView *v=&a->pane->rec;
  assert(a->pane->count==9 && v->n==9);
  const char *ids[]={"unread","all","parent",CHILD,"a","b","f",SRC,"z"};
  for (int i=0;i<9;i++) assert(!strcmp(v->rows[i].id,ids[i]));
  assert(!*v->rows[4].sub && !*v->rows[2].sub);
  assert(!strcmp(v->rows[6].sub,"Feed unavailable"));
  rf_ui_begin(&a->ui,a->renderer,a->theme,1,100);
  int edge=count_edge(a,3,0); /* 5001 unread */
  assert(edge>300 && count_edge(a,0,0)==edge && count_edge(a,2,1)==edge);
  assert(count_edge(a,1,0)==-1); /* All has no badge. */
  assert(a->ui.icons[RF_ICON_LIST] && a->ui.icons[RF_ICON_DOT]);
  rec_window(&a->store,v,"",4,RF_PAGE_MAX);
  assert(count_edge(a,4,1)==-1 && count_edge(a,5,0)==-1); /* Hide zeroes. */
  rec_window(&a->store,v,"",7,RF_PAGE_MAX);
  assert(count_edge(a,7,0)==edge);
  /* The same roles in a podcast collection must not inherit news artwork. */
  v->podcast=1;
  RFRecRole saved=v->rows[0].role;
  const RFRecRole roles[]={REC_UP_NEXT,REC_ALL,REC_PROGRESS};
  const RFIcon expected[]={RF_ICON_STEP,RF_ICON_LIST,RF_ICON_CLOCK};
  for (size_t i=0;i<SDL_arraysize(roles);++i) {
    v->rows[0].role=roles[i];
    rec_draw(a,a->pane,7,0,0,360,RF_STATE_NORMAL);
    assert(a->ui.icons[expected[i]]);
  }
  v->rows[0].role=saved;
  v->podcast=0;
  rf_ui_purge(&a->ui);
}

static void check_history_states(App *a)
{
  Pane *p=a->pane;
  p->screen=DETAIL; p->module=RF_MESS;
  a->sync.mess.state=RF_CURRENT;
  assert(history_hint(a) && !strcmp(history_hint(a),"Loading messages…"));
  a->sync.history.state=RF_STALE;
  assert(history_hint(a) && !strcmp(history_hint(a),"Messages unavailable · retrying"));
  p->count=1;
  assert(!history_hint(a)); /* Keep the last committed window readable. */
  p->count=0;
  a->sync.history.state=RF_UNAUTHORIZED;
  assert(history_hint(a) && !strcmp(history_hint(a),"Access denied"));
  a->sync.history.state=RF_CURRENT;
  assert(history_hint(a) && !strcmp(history_hint(a),"No messages yet"));
  p->module=RF_FLOOR;
  a->sync.history.state=RF_OFFLINE;
  assert(history_hint(a) && !strcmp(history_hint(a),"Transcript unavailable · retrying"));
  p->screen=LIST;
  assert(!history_hint(a));
  /* 640x1136 at 2x, excluding the 20-point status bar. */
  a->width=320; a->height=548;
  assert(footer_top(a)==496);
  assert(hit(a,38,520)==ELEM_F_READ);
  assert(hit(a,166,520)==ELEM_VIEW);
  assert(hit(a,243,520)==ELEM_FIND);
  assert(hit(a,292,520)==ELEM_NEW_GOAL);
  /* A focus left over from a larger menu must not slide past the last choice. */
  RFMenuItem items[]={{.id=ELEM_SORT_OPTION},{.id=ELEM_SORT_OPTION+1}};
  RFMenu menu={.items=items,.count=2,.focus=2,.fullscreen=1};
  RFControls first={.find_id=ELEM_SORT_OPTION};
  choice_menu(a,&first,(SDL_Rect){8,520,100,28},&menu,174);
  assert(first.result==ELEM_SORT_OPTION);
  p->screen=HOME; p->module=0;
  a->sync=(RFSyncStatus){0};
}

static void check_floor_preview(App *a)
{
  RFSession s={.key="session",.title="Test"};
  RFSessionQuery q={.scope=RF_SCOPE_ALL};
  RFSessionModel model={0};
  assert(!rf_store_begin(&a->store));
  assert(!rf_store_session(&a->store,&s));
  assert(!rf_store_entry(&a->store,RF_MESS,s.key,"same",1,"S","other room"));
  assert(!rf_session_refresh(&a->store,&q,&model) && model.count==1);
  assert(!model.units->has_entries);
  assert(!rf_store_entry(&a->store,RF_FLOOR,s.key,"card",1,"Agent",""));
  assert(!sqlite3_exec(a->store.db,"INSERT INTO documents VALUES"
    "(2,'session','card','',0,'rf-md-1','desc:1',1,'',7,'**Doc**','[]','','')",NULL,NULL,NULL));
  assert(!rf_session_refresh(&a->store,&q,&model) && model.count==1);
  assert(model.units->has_entries);
  strcpy(s.answer,"Plain preview");
  assert(!rf_store_session(&a->store,&s));
  assert(!rf_session_refresh(&a->store,&q,&model) && model.count==1);
  assert(!strcmp(model.units->preview,s.answer));
  RFUnit row=*model.units;
  struct tm local={.tm_year=126,.tm_mon=11,.tm_mday=31,.tm_hour=9,.tm_min=7,.tm_isdst=-1};
  row.updated=mktime(&local);
  char meta[RF_SMALL_SIZE+64];
  assert(!strcmp(session_metadata(meta,&row,(RFCivil){2026,12,31}),"Today 09:07"));
  row.managed=1;
  strcpy(row.participant,"planner");
  assert(!strcmp(session_metadata(meta,&row,(RFCivil){2027,1,1}),"Yesterday 09:07 · Planner"));
  assert(!strcmp(session_metadata(meta,&row,(RFCivil){2027,1,2}),"Dec 31, 2026 09:07 · Planner"));
  row.has_session=0; row.updated=0; strcpy(row.agent,"engineer");
  assert(!strcmp(session_metadata(meta,&row,(RFCivil){2027,1,2}),"Engineer"));
  assert(!sqlite3_exec(a->store.db,"UPDATE sessions SET deadline=1700864000,keep=0 WHERE key='session'",NULL,NULL,NULL));
  assert(!rf_session_refresh(&a->store,&q,&model));
  assert(model.units->deadline==1700864000);
  RFFloorAccess state=rf_floor_access(&a->store,s.key);
  assert(state.retention && !state.keep && state.deadline==1700864000);
  assert(!sqlite3_exec(a->store.db,"UPDATE sessions SET deadline=0,keep=1 WHERE key='session'",NULL,NULL,NULL));
  state=rf_floor_access(&a->store,s.key);
  assert(state.keep && !state.deadline);
  rf_session_clear(&model);
  assert(!rf_store_rollback(&a->store));
}

static void check_floor_notified(SDL_Window *window,SDL_Renderer *renderer)
{
  App *a=calloc(1,sizeof *a);
  assert(a);
  a->pane=a->panes;
  a->window=window;
  a->renderer=renderer;
  a->networked=1;
  a->theme=&rf_after_hours;
  layout(a,window);
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK);
  assert(!sqlite3_exec(a->store.db,
    "INSERT INTO sessions(key,title,modified,m_run,is_root) VALUES('rev-fixture','Test',1,'fixture-run',1),"
    "('rev-child','Child',2,'fixture-run',0);"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) VALUES"
    "(2,'rev-fixture','card',1,'Agent','fallback','answer',1000),"
    "(2,'rev-child','card',2,'Child','child fallback','answer',2000);"
    "INSERT INTO floor_lines VALUES('rev-fixture',9,1,'Child','',1,0,'rev-child');"
    "INSERT INTO noc_transcripts VALUES('rev-fixture','',0,4),('rev-child','',0,4);"
    "INSERT INTO noc_targets VALUES(2,'rev-fixture','','',1);"
    "INSERT INTO floor_view VALUES('rev-fixture',0,0,0,1,0);"
    "INSERT INTO documents VALUES(2,'rev-fixture','card','',0,'rf-md-1','desc:4',1,'',7,'**Doc**','[]','',''),"
    "(2,'rev-child','card','',0,'rf-md-1','desc:4',1,'',9,'**Child**','[]','','');",
    NULL,NULL,NULL));
  activate_control(a,ELEM_FLOOR);
  assert(a->leaf==LIST && a->pane->count==4 && !sessions_mode(a));
  const RFIcon icons[]={RF_ICON_CLOCK,RF_ICON_ATOM,RF_ICON_TERMINAL,RF_ICON_LIST};
  rf_ui_begin(&a->ui,renderer,a->theme,1,100);
  for (int i=0;i<4;i++) {
    floor_collection_draw(a,a->pane,i,0,0,320,RF_STATE_NORMAL);
    assert(a->ui.icons[icons[i]]);
    assert(hit(a,60,list_top(a)+i*RF_CELL_HEIGHT+10)==ELEM_ROWS+i);
  }
  rf_ui_purge(&a->ui);
  for (int i=0;i<4;i++) {
    activate_control(a,ELEM_ROWS+i);
    assert(a->leaf==WORKSPACE_DEPTH && sessions_mode(a));
    assert(a->pane->count==(i==1 || i==3));
    if (i!=3) activate_control(a,ELEM_BACK);
  }
  Pane *list=a->pane;
  assert(list->q.scope==RF_SCOPE_ALL);
  activate_control(a,ELEM_VIEW);
  RFMenuItem options[RF_ROOT_LIMIT];
  RFMenu view=floor_menu(list,options);
  assert(view.count==4 && options[0].checked && !options[1].checked && options[2].checked && !options[3].checked);
  activate_control(a,options[1].id);
  activate_control(a,ELEM_VIEW);
  activate_control(a,options[3].id);
  assert(!list->list_menu && list->q.sort==RF_SORT_OLDEST && list->q.unread && !list->count);
  activate_control(a,ELEM_VIEW);
  activate_control(a,options[2].id);
  assert(list->q.sort==RF_SORT_OLDEST && !list->q.unread && list->count==1);
  activate_control(a,ELEM_ROWS);
  Pane *p=a->pane;
  assert(a->leaf==CHAT_DEPTH && p->can_queue && p->tier==4 && p->count==1 && p->lead_only);
  assert(!p->agents_open && p->access.root && !p->access.goal_unread);
  assert(!sqlite3_exec(a->store.db,"UPDATE sessions SET m_agent='agent-001',m_request='request-fixture' WHERE key='rev-fixture';"
    "UPDATE sessions SET m_agent='agent-002',m_parent='rev-fixture',m_request='request-fixture',unread=1 WHERE key='rev-child';"
    "INSERT INTO sessions(key,title,modified,m_run,is_root,m_request,m_agent,m_parent) VALUES"
    "('rev-nested','Grandchild',3,'fixture-run',0,'request-fixture','agent-003','rev-child');",NULL,NULL,NULL));
  assert(rf_floor_access(&a->store,p->thread).goal_unread);
  activate_control(a,ELEM_BACK);
  sessions_rebuild(a);
  RFRoute link;
  char url[RF_URL_SIZE];
  const char *nested="/floor/sessions/rev-nested?scope=all&tier=3&order=newest&errors=1";
  assert(rf_floor_save_preferences(&a->store,"rev-nested",4,0,0));
  assert(rf_route_parse(nested,&link) && navigation_floor_target(a,&link,&list->smodel)==1);
  assert(a->leaf==CHAT_DEPTH+2 && !strcmp(a->panes[CHAT_DEPTH].thread,"rev-fixture"));
  assert(!strcmp(a->panes[CHAT_DEPTH+1].thread,"rev-child"));
  assert(navigation_url(a->pane,url) && !strcmp(url,nested));
  RFFloorPreferences saved=rf_floor_preferences(&a->store,"rev-nested");
  assert(saved.tier==4 && !saved.newest && !saved.errors);
  assert(rf_route_parse("/floor/sessions/rev-nested?order=newest&tier=invalid&errors=8",&link));
  assert(!link.params[RF_PARAM_TIER] && !link.params[RF_PARAM_ERRORS] && link.params[RF_PARAM_ORDER]==2);
  activate_control(a,ELEM_BACK);
  assert(!strcmp(a->pane->thread,"rev-child"));
  activate_control(a,ELEM_BACK);
  assert(a->pane==p);
  // @relation(RF-SWT-HELM-039, scope=range_start, role=Test)
  activate_control(a,ELEM_BACK);
  #define RANKED_KEY "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
  assert(!sqlite3_exec(a->store.db,"UPDATE sessions SET key='" RANKED_KEY "' WHERE key='rev-child';"
    "UPDATE sessions SET m_parent='" RANKED_KEY "' WHERE key='rev-nested'",NULL,NULL,NULL));
  sessions_rebuild(a);
  const char *via="/floor/sessions/rev-nested?scope=all&tier=3&order=newest&errors=1&sort=duration&fromStats=" RANKED_KEY;
  assert(rf_route_parse(via,&link) && navigation_floor_target(a,&link,&list->smodel)==1);
  assert(a->leaf==CHAT_DEPTH+3 && navigation_url(a->pane,url) && !strcmp(url,via));
  activate_control(a,ELEM_BACK);
  assert(!strcmp(a->pane->thread,RANKED_KEY));
  activate_control(a,ELEM_BACK);
  assert(a->pane->stats_open && a->pane->stats_tab==3 && a->pane->agent_order==2);
  assert(navigation_url(a->pane,url) && strstr(url,"/rev-fixture/stats?") && strstr(url,"tab=agents&sort=duration"));
  activate_control(a,ELEM_BACK);
  assert(a->pane==p && p->newest);
  activate_control(a,ELEM_BACK);
  assert(rf_route_parse("/floor/sessions/rev-fixture?scope=all",&link));
  assert(navigation_floor_target(a,&link,&list->smodel)==1 && a->pane==p && !p->newest);
  assert(!sqlite3_exec(a->store.db,"UPDATE sessions SET key='rev-child' WHERE key='" RANKED_KEY "'; DELETE FROM sessions WHERE key='rev-nested'; UPDATE sessions SET m_request='',m_agent='',m_parent='',unread=0;",NULL,NULL,NULL));
  #undef RANKED_KEY
  // @relation(RF-SWT-HELM-039, scope=range_end)
  /* Keep exercising aggregate cache invalidation without a picker. */
  p->lead_only=0;
  refresh_visible_detail(a);
  assert(p->count==2);
  a->entering=a->slide=0;
  assert(advance(a,0));
  activate_control(a,ELEM_ROWS+1);
  assert(p->reader.text && p->reader.doc.has_pieces && p->documents[0].serial &&
    !strcmp(p->reader.source,"rev-child"));
  unsigned report=p->reader.doc.serial,preview=p->documents[0].serial;

  assert(!rf_store_entry(&a->store,RF_MESS,"other","beat",1,"Fixture","heartbeat"));
  ++published;
  assert(advance(a,0) && a->noc_revision==published);
  assert(p->reader.doc.serial==report && p->documents[0].serial==preview);

  /* Even an unusable continuation can only affect backfill, not the
   * committed tier or the authority of already-downloaded cards. */
  RFStoreVersion before=rf_store_floor_version(&a->store);
  assert(!sqlite3_exec(a->store.db,"UPDATE noc_transcripts SET cursor=hex(zeroblob(1025)),older=200"
    " WHERE id='rev-fixture'",NULL,NULL,NULL));
  assert(rf_store_same_version(before,rf_store_floor_version(&a->store)));
  assert(rf_noc_tier(&a->store,p->thread)==4);

  /* A committed tier/permission change is visible before any notification. */
  assert(!sqlite3_exec(a->store.db,"BEGIN; UPDATE noc_transcripts SET tier=1 WHERE id='rev-fixture';"
    "UPDATE floor_view SET reply=0 WHERE id='rev-fixture';"
    "UPDATE noc_targets SET enabled=0 WHERE id='rev-fixture'; COMMIT",NULL,NULL,NULL));
  a->dirty=1;
  assert(advance(a,0));
  assert(p->tier==1 && !p->can_queue && !p->reader.text && p->count==1 &&
    p->win_entries[0].doc_state==RF_DOC_STALE && !p->win_entries[0].origin[0]);
  assert(!sqlite3_exec(a->store.db,
    "UPDATE sessions SET m_agent='agent-002',m_request='request-op',m_status='running',is_root=0 WHERE key='rev-fixture';"
    "INSERT INTO requests(id,status,run) VALUES('request-op','running','fixture-run');"
    "INSERT INTO floor_live VALUES('request-op','fixture-run',1,1,strftime('%s','now'));",NULL,NULL,NULL));
  strcpy(p->draft,"reply draft");
  refresh_visible_detail(a);
  SDL_Rect b;
  assert(p->steer && p->can_queue && !*p->draft && !strcmp(p->request_id,"request-op"));
  assert(box_for(a,ELEM_COMPOSER,&b));
  activate_control(a,ELEM_MORE);
  assert(!box_for(a,ELEM_TOOL0+4,&b) && !box_for(a,ELEM_TOOL0+2,&b) && !box_for(a,ELEM_TOOL0+1,&b));
  activate_control(a,ELEM_MENU_CLOSE);
  strcpy(p->draft,"instruction"); assert(compose_ready(a));
  assert(!sqlite3_exec(a->store.db,"UPDATE floor_live SET steer=0",NULL,NULL,NULL));
  refresh_visible_detail(a);
  assert(!compose_ready(a) && !p->steer && !strcmp(p->draft,"reply draft"));
  assert(!sqlite3_exec(a->store.db,"UPDATE floor_live SET steer=1",NULL,NULL,NULL));
  refresh_visible_detail(a);
  assert(p->steer && !strcmp(p->draft,"instruction"));
  p->pressed=ELEM_QUEUE;
  /* Settled sessions leave the active request queue before replies are enabled. */
  assert(!sqlite3_exec(a->store.db,"DELETE FROM requests; UPDATE sessions SET m_status='complete';"
    "UPDATE floor_view SET reply=1; UPDATE noc_targets SET enabled=1",NULL,NULL,NULL));
  refresh_visible_detail(a);
  assert(!p->steer && !p->can_queue && p->pressed!=ELEM_QUEUE && !strcmp(p->draft,"reply draft"));
  assert(!box_for(a,ELEM_COMPOSER,&b));
  chat_clear(p);
  rf_session_clear(&list->smodel);
  rf_store_close(&a->store);
  published=0;
  free(a);
}

/* VM work, not wall time: opening a populated list must not walk thousands
 * of episodes or their pending overlay rows to display the first page. */
static int count_vm(void *context)
{
  ++*(int *)context;
  return 0;
}

static void check_rec_open_work(RFStore *db)
{
  RFRecRow rows[RF_PAGE_MAX];
  const struct {const char *scope; int podcast,count,unread;} cases[]={
    {"",1,7,5002}, {"up-next",1,5002,1}, {"unplayed",1,5002,1},
    {"",0,9,5001}, {"unread",0,5001,1}, {SRC,1,5001,1}, {SRC,0,5001,1}
  };
  int work[SDL_arraysize(cases)]={0};
  for (size_t i=0;i<SDL_arraysize(cases);++i) {
    sqlite3_progress_handler(db->db,100,count_vm,&work[i]);
    assert(rec_collection_count(db,cases[i].scope,cases[i].podcast)==cases[i].count);
    assert(rec_collection_fetch(db,rows,RF_PAGE_MAX,cases[i].scope,0,(RFRecSeek){0},cases[i].podcast)==
      SDL_min(cases[i].count,RF_PAGE_MAX));
    sqlite3_progress_handler(db->db,0,NULL,NULL);
    assert(rows[0].unread==cases[i].unread);
    fprintf(stderr,"REC first page (%s %s): ~%d VM steps\n",cases[i].podcast ? "podcast" : "news",
      *cases[i].scope ? cases[i].scope : "menu",work[i]*100);
  }
  for (size_t i=0;i<SDL_arraysize(cases);++i) assert(work[i]<150);
}

/* A removed show can own the entire newest end of the date index. Its
 * archive must not be walked just to open the active All Episodes list. */
static void check_podcast_inactive_prefix(RFStore *db)
{
  RFRecRow rows[RF_PAGE_MAX],expected[RF_PAGE_MAX];
  assert(rec_collection_fetch(db,expected,RF_PAGE_MAX,"all",0,(RFRecSeek){0},1)==RF_PAGE_MAX);
  assert(!sqlite3_exec(db->db,"SAVEPOINT inactive;"
    "INSERT INTO rec_sources VALUES(0,'removed','Removed',0,0,0);"
    "INSERT INTO rec_shows VALUES(0,'removed','Removed',0,1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<4096) "
    "INSERT INTO rec_items SELECT 0,printf('inactive%05d',i),'removed',9000000000000+i,'Old','','','','full','',1 FROM n;",
    NULL,NULL,NULL));
  int work=0;
  sqlite3_progress_handler(db->db,100,count_vm,&work);
  assert(rec_collection_fetch(db,rows,RF_PAGE_MAX,"all",0,(RFRecSeek){0},1)==RF_PAGE_MAX);
  sqlite3_progress_handler(db->db,0,NULL,NULL);
  for (int i=0;i<RF_PAGE_MAX;i++) assert(!strcmp(rows[i].id,expected[i].id));
  fprintf(stderr,"All Episodes with inactive prefix: ~%d VM steps\n",100*work);
  assert(work<150);
  /* Eligibility is live, not baked into the head. An earlier NULL sorts
   * first and cannot be used as the lower bound of a tuple comparison. */
  assert(!sqlite3_exec(db->db,"UPDATE rec_shows SET active=1 WHERE id='removed'",NULL,NULL,NULL));
  assert(rec_collection_fetch(db,rows,1,"all",0,(RFRecSeek){0},1)==1 && !strcmp(rows[0].id,"inactive04096"));
  assert(!sqlite3_exec(db->db,"UPDATE rec_items SET stamp=NULL WHERE id='inactive00002'",NULL,NULL,NULL));
  assert(rec_collection_fetch(db,rows,1,"all",0,(RFRecSeek){0},1)==1 && !strcmp(rows[0].id,"inactive00002"));
  assert(!sqlite3_exec(db->db,"ROLLBACK TO inactive; RELEASE inactive",NULL,NULL,NULL));
}

static void check_rec_keyset_work(RFStore *db)
{
  /* One long run of equal publication stamps: seeking must use the ID as
   * part of the index range, not walk all preceding ties on each page. */
  static const char *scopes[]={"all","up-next","unplayed",SRC};
  for (int podcast=0;podcast<=1;++podcast) for (size_t i=0;i<SDL_arraysize(scopes);++i) {
    if (!podcast && (i==1 || i==2)) continue;
    RFRecRow order[RF_PAGE_MAX],page[RF_PAGE_MAX];
    assert(rec_collection_fetch(db,order,RF_PAGE_MAX,scopes[i],3000,(RFRecSeek){0},podcast)==RF_PAGE_MAX);
    for (int direction=-1;direction<=1;direction+=2) {
      const RFRecRow *anchor=&order[direction<0 ? RF_PAGE_MAX-1 : 0];
      RFRecSeek seek={.direction=direction,.stamp=anchor->order,.tie=anchor->tie};
      strcpy(seek.id,anchor->id);
      int work=0;
      sqlite3_progress_handler(db->db,100,count_vm,&work);
      assert(rec_collection_fetch(db,page,RF_PAGE_MAX,scopes[i],0,seek,podcast)==RF_PAGE_MAX);
      sqlite3_progress_handler(db->db,0,NULL,NULL);
      for (int row=0;row<RF_PAGE_MAX;++row) assert(!strcmp(page[row].id,order[row].id));
      assert(work<150);
    }
  }
}

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
#ifdef RF_HELM_MEDIA
static void check_podcast_covers(App *a)
{
  /* Even 24 maximum-size previews fit the ordinary budget. Displaying
   * the oldest protects it when the next offscreen result arrives. */
  RFPodEpisode episode={.artwork=AUDIO};
  int first=-1,second=-1;
  for (int i=0;i<=MEDIA_PREVIEWS;i++) {
    char id[65],key[MEDIA_KEY_SIZE];
    snprintf(id,sizeof id,"%064x",i+1);
    assert(!rf_media_key_of(key,sizeof key,id,"podart:" AUDIO,RF_POD_PREVIEW));
    int w=384,h=384;
    unsigned char *rgba=calloc((size_t)w*h,4);
    assert(rgba);
    rf_podcast_thumbnail(rgba,&w,&h);
    assert(w==128 && h==128);
    int slot=media_cache_put(a,key,rgba,w,h);
    assert(slot>=0);
    if (i==0) first=slot;
    if (i==1) second=slot;
    if (i==MEDIA_PREVIEWS-1) {
      snprintf(id,sizeof id,"%064x",1);
      assert(podcast_picture(a,id,&episode,0)==first);
      assert(podcast_picture_part(a,id,&episode,0,-1)<0);
    }
    if (i==MEDIA_PREVIEWS) assert(slot==second && slot!=first);
  }
  for (int i=0;i<MEDIA_PREVIEWS;i++) {
    SDL_DestroyTexture(a->media_tex[i]);
    a->media_tex[i]=NULL;
  }
}
#endif

static void check_podcasts(App *a)
{
#ifdef RF_HELM_MEDIA
  check_podcast_covers(a);
#endif
  assert(!sqlite3_exec(a->store.db,
    "INSERT INTO rec_shows VALUES(0,'" SRC "','Shared show',1,1),(0,'" SHOW "','Podcast only',1,1);"
    "INSERT INTO rec_show_folders VALUES(0,'" SRC "','pod-parent','Shows',''),(0,'" SHOW "','pod-parent','Shows',''),"
      "(0,'" SRC "','" POD_CHILD "','Nested','pod-parent'),(0,'" SHOW "','" POD_CHILD "','Nested','pod-parent');"
    "INSERT INTO rec_sources VALUES(0,'" SHOW "','Podcast only',0,0,0);"
    "INSERT INTO rec_items VALUES(0,'" EP2 "','" SHOW "',300,'Second episode','','','','full','ref',0);"
    "INSERT INTO rec_pod_state VALUES(0,'configured',7);"
    "INSERT INTO rec_podcasts VALUES(0,'" ITEM "','" AUDIO "','audio/mpeg',100,60000,'',0,0,0,0,1,15000,200,0,2),"
      "(0,'" EP2 "','','',0,0,'',0,0,0,0,0,0,0,0,1);"
    "INSERT INTO rec_pod_order VALUES(0,'" ITEM "',2),(0,'" EP2 "',1);",NULL,NULL,NULL));
  check_rec_open_work(&a->store);
  check_podcast_inactive_prefix(&a->store);
  check_rec_keyset_work(&a->store);
  assert(rec_count(&a->store,"history")==0); /* No Podcast-only entry in News. */
  assert(rec_collection_count(&a->store,"unplayed",1)==5002);
  assert(rec_collection_count(&a->store,"pod-parent",1)==5002); /* Distinct across placements. */
  /* A cached projection predating the bookmark policy is safe even offline. */
  assert(rec_collection_count(&a->store,"in-progress",1)==0);
  RFRecRow stale;
  assert(rec_collection_fetch(&a->store,&stale,1,"up-next",5000,(RFRecSeek){0},1)==1);
  assert(!strcmp(stale.id,ITEM) && stale.episode.position==0 && stale.episode.listened==200);
  assert(!sqlite3_exec(a->store.db,"UPDATE rec_podcasts SET duration=600000,position=150000 WHERE id='" ITEM "'",NULL,NULL,NULL));
  assert(rec_collection_count(&a->store,"in-progress",1)==1);
  assert(rec_collection_count(&a->store,"downloaded",1)==0); /* Worker tables need not exist yet. */
  assert(!sqlite3_exec(a->store.db,
    "CREATE TABLE podcast_files(id TEXT PRIMARY KEY,ref,version,mime,bytes,received,state,error);"
    "CREATE TABLE podcast_settings(singleton INTEGER PRIMARY KEY,allow_other,wifi,usage,available,persisted,error);"
    "INSERT INTO podcast_settings VALUES(1,0,-1,123,456,0,'Storage pressure');"
    "INSERT INTO podcast_files VALUES('" ITEM "','" AUDIO "','v','audio/mpeg',100,100,'ready',''),"
    "('" EP2 "','old','v','audio/mpeg',100,100,'ready','');",NULL,NULL,NULL));
  assert(rec_collection_count(&a->store,"downloaded",1)==1); /* Obsolete representations are not playable. */
  RFRecRow rows[3];
  assert(rec_collection_fetch(&a->store,rows,3,"",2,(RFRecSeek){0},1)==3);
  assert(rows[0].role==REC_ALL && !strcmp(rows[0].title,"All") && rows[1].divider && !strcmp(rows[2].title,"Shows / Nested") && rows[2].unread==5002);
  assert(rec_collection_fetch(&a->store,rows,3,"",5,(RFRecSeek){0},1)==2);
  assert(rows[0].divider && rows[0].role==REC_FEED && !rows[1].divider);
  char path[256];
  assert(rf_media_request_path(path,sizeof path,ITEM,"podart:" AUDIO,-1));
  assert(!strcmp(path,"/api/rec/media?id=" ITEM "&asset=" AUDIO));
  assert(!rf_media_request_path(path,sizeof path,ITEM,"podart:https://example.invalid/a",-1));
  assert(!rf_media_request_path(path,sizeof path,ITEM,"podart:" AUDIO,0));
  assert(rec_collection_count(&a->store,"up-next",1)==5002); /* Ignore legacy manual ordinals. */
  assert(rec_collection_position(&a->store,"up-next",EP2,1)==5001);
  assert(rec_collection_fetch(&a->store,rows,3,"up-next",4999,(RFRecSeek){0},1)==3);
  assert(!strcmp(rows[1].id,ITEM) && !strcmp(rows[2].id,EP2));
  assert(rows[2].episode.file==POD_NO_AUDIO && rows[1].episode.file==POD_READY);
  RFRecSeek seek={.direction=-1,.stamp=rows[2].order,.tie=rows[2].tie};
  strcpy(seek.id,rows[2].id);
  assert(rec_collection_fetch(&a->store,rows,2,"up-next",0,seek,1)==2);
  assert(!strcmp(rows[0].id,ITEM) && !strcmp(rows[1].id,EP2)); /* Seeks include the anchor. */
  assert(rec_collection_fetch(&a->store,rows,3,"all",0,(RFRecSeek){0},1)==3);
  assert(!strcmp(rows[0].id,EP2));
  assert(!sqlite3_exec(a->store.db,"UPDATE rec_items SET read=1 WHERE id='" EP2 "'",NULL,NULL,NULL));
  assert(rec_collection_count(&a->store,"unplayed",1)==5001);
  assert(rec_collection_count(&a->store,"played",1)==1); /* Shared read state. */
  assert(rec_collection_count(&a->store,"history",1)==1); /* Marked read, not listened. */
  assert(rec_collection_position(&a->store,"unplayed",EP2,1)==-1);
  /* A bulk operation remains visible through the newest per-episode override
   * and after rejection of the older operation. Neither count scans overlays. */
  assert(!sqlite3_exec(a->store.db,"SAVEPOINT overlay;"
    "INSERT INTO rec_pending SELECT id,'bulk',1,NULL FROM rec_items WHERE stage=0;"
    "INSERT INTO rec_pending VALUES('" ITEM "','single',0,NULL)",NULL,NULL,NULL));
  int work=0;
  sqlite3_progress_handler(a->store.db,100,count_vm,&work);
  assert(rec_collection_count(&a->store,"up-next",1)==1);
  assert(rec_collection_fetch(&a->store,rows,3,"up-next",0,(RFRecSeek){0},1)==1);
  assert(!strcmp(rows[0].id,ITEM));
  assert(rec_collection_fetch(&a->store,rows,3,"",0,(RFRecSeek){0},1)==3 && rows[0].unread==1);
  assert(rec_count(&a->store,"unread")==1);
  sqlite3_progress_handler(a->store.db,0,NULL,NULL);
  assert(work<150);
  assert(!sqlite3_exec(a->store.db,"DELETE FROM rec_pending WHERE op='bulk';",NULL,NULL,NULL));
  assert(rec_collection_count(&a->store,"up-next",1)==5001);
  assert(!sqlite3_exec(a->store.db,"ROLLBACK TO overlay;RELEASE overlay",NULL,NULL,NULL));
  assert(rec_collection_count(&a->store,"up-next",1)==5001);

#ifdef RF_HELM_MEDIA
  int queued,unknown,failed,initial;
  assert(rf_store_outbox_counts(&a->store,&initial,&unknown,&failed)==SQLITE_OK);
  assert(go(a,HOME)); select_screen(a);
  RFRoute route;
  assert(rf_route_parse("/rec/podcasts/items/" ITEM,&route));
  assert(navigation_start(a,&route)==0 && navigation_continue(a,&route)==1);
  Pane *notes=a->pane;
  assert(notes->rec.podcast && notes->rec.loaded && !notes->rec.seen && !notes->rec.automatic);
  assert(notes->rec.episode.file==POD_CHECKING); /* Index-only rows are not playable copies. */
  char url[RF_URL_SIZE];
  assert(navigation_url(notes,url) && !strcmp(url,"/rec/podcasts/items/" ITEM));
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==initial);
  activate_control(a,ELEM_BACK);
  assert(a->pane->rec.podcast && !strcmp(a->pane->thread,"all"));
  a->pane->lv.pos=60.0*rec_collection_position(&a->store,"all",ITEM,1);
  prepare_rows(a);
  int rank=rec_collection_position(&a->store,"all",ITEM,1);
  activate_control(a,ELEM_ROWS+rank); /* Open notes with an explicit tap. */
  assert(a->pane->workspace==REC_READER && !a->pane->rec.seen);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==initial);
  a->sync.rec.state=RF_UNAUTHORIZED;
  activate_control(a,ELEM_REC_READ);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==initial);
  a->sync.rec.state=RF_OFFLINE;
  assert(rec_collection_position(&a->store,"up-next",EP2,1)==-1);
  assert(rec_collection_count(&a->store,"up-next",1)==5001);
  prepare_rows(a);
  activate_control(a,ELEM_REC_READ);
  assert(rec_collection_count(&a->store,"unplayed",1)==5000);
  assert(rec_collection_count(&a->store,"up-next",1)==5000);
  assert(a->pane->workspace==REC_READER && !strcmp(a->pane->thread,ITEM));
  prepare_rows(a);
  activate_control(a,ELEM_REC_READ);
  assert(rec_collection_count(&a->store,"up-next",1)==5001);
  assert(rec_collection_count(&a->store,"unplayed",1)==5001);
  assert(go(a,HOME)); select_screen(a);
  assert(rf_route_parse("/rec/podcasts/settings",&route));
  assert(navigation_start(a,&route)==1);
  assert(navigation_url(a->pane,url) && !strcmp(url,"/rec/podcasts"));
  assert(go(a,HOME)); select_screen(a);
  assert(rf_route_parse("/rec/podcasts/feeds/" POD_CHILD,&route));
  assert(navigation_start(a,&route)==0 && navigation_continue(a,&route)==1);
  assert(a->pane->count==5002 && a->pane->rec.podcast);
  activate_control(a,ELEM_REC_READ);
  assert(a->pane->rec.confirm==ELEM_REC_READ && a->pane->rec.affected==5001);
  activate_control(a,ELEM_VIDEO_CONFIRM);
  assert(rec_collection_count(&a->store,"unplayed",1)==0);
  prepare_rows(a);
  activate_control(a,ELEM_REC_UNREAD);
  assert(a->pane->rec.confirm==ELEM_REC_UNREAD && a->pane->rec.affected==5002);
  activate_control(a,ELEM_VIDEO_DISMISS);
  assert(rec_collection_count(&a->store,"up-next",1)==0);
  activate_control(a,ELEM_REC_UNREAD); activate_control(a,ELEM_VIDEO_CONFIRM);
  assert(rec_collection_count(&a->store,"up-next",1)==5002);
  activate_control(a,ELEM_BACK); activate_control(a,ELEM_BACK); prepare_rows(a);
  assert(a->pane->media_route==LINK_REC && a->pane->media->badges[1]==5002);
  assert(a->pane->media->badges[0]==5001); /* Episode-only source stays out of News. */
  assert(go(a,HOME)); select_screen(a);
  assert(rf_route_parse("/rec/items/" EP2,&route));
  a->sync.rec.state=RF_CURRENT;
  assert(navigation_start(a,&route)==0 && navigation_continue(a,&route)==-1);
#endif
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

#include "rec_async_test.h"
#include "rec_news_scope_test.h"

static void same_geometry(const RFMarkdown *d,const RFMarkdown *ref)
{
  assert(d->rows==ref->rows && d->nblocks==ref->nblocks && d->count==ref->count);
  for (int i=0;i<d->nblocks;i++) {
    assert(d->blocks[i].row==ref->blocks[i].row && d->blocks[i].bottom==ref->blocks[i].bottom);
    assert(d->blocks[i].overflow==ref->blocks[i].overflow);
  }
  for (int i=0;i<d->count;i++) {
    const RFMarkdownRun *a=d->runs+i,*b=ref->runs+i;
    assert(a->row==b->row && a->x==b->x && a->w==b->w && a->n==b->n && a->image==b->image);
    assert(!a->n || !memcmp(a->text,b->text,(size_t)a->n));
    assert(a->url ? b->url && !strcmp(a->url,b->url) : !b->url);
    if (a->url && a->w) assert(rf_md_hit(d,a->row,a->x)==rf_md_hit(ref,b->row,b->x));
  }
}

static void check_reading_layout(App *a)
{
  char body[8192],*at=body;
  for (int i=1;i<=48;i++)
    at+=sprintf(at,"**Observation %03d:** Basalt samples at point %03d were logged with the evening readings.\n\n",i*3,i*7);
  strcpy(at,"[Office filing](https://example.invalid/guide) [bad](javascript:alert)\n\n"
    "日本語。、 *e*&#x301;lan 👩‍💻 العربية\n\n| office | filing |\n|---|---|\n| AV | To |\n\n"
    "```\n\tlong line abcdefghijklmnopqrstuvwxyz01234567890123456789\n```\n\nTail sentinel");
  Pane *p=a->pane;
  RFMarkdown ref={0};
  measures=0;
  assert(rf_markdown(&ref,body,320));
  unsigned eager=measures;
  measures=0;
  mail_document_open(p,320,"Title","Sender",body,RF_DOC_READY);
  RFMailDocument *mail=&p->mail.document;
  assert(!p->mail.status && measures*4<eager*3); /* At least 25% fewer exact shapes. */
  same_geometry(mail->doc,&ref);
  assert(p->count==mail->header_rows+ref.rows);

  /* Jump straight to the exact bottom, without visiting the middle. */
  RowCtx rc={.app=a};
  RFListModel model=make_model(&rc);
  int area=list_height(a);
  rf_list_scroll_to(&p->lv,&model,area,INT_MAX);
  assert(p->lv.pos==p->count*RF_MD_LINE-area);
  RFRange visible=rf_list_range(&p->lv,area,RF_MD_LINE,(size_t)p->count);
  assert(visible.first<visible.end && visible.end==(size_t)p->count);

  /* Mail resize snaps to the row containing the old body byte anchor. */
  int old=ref.blocks[45].row,anchor=old;
  p->lv.pos=(mail->header_rows+old)*RF_MD_LINE+7;
  assert(rf_md_reflow(&ref,440,&anchor));
  mail_reflow(p,440);
  assert(p->lv.pos==(mail->header_rows+anchor)*RF_MD_LINE);
  same_geometry(mail->doc,&ref);
  assert(p->count==mail->header_rows+ref.rows && !strcmp(rf_md_copy(mail->doc,ref.nblocks-1),"Tail sentinel"));
  mail_document_clear(mail);
  rf_markdown_clear(&ref);

  const char *mixed="AV office  filing WWW tiny fit test   trailing words AV fi fl To Wa.\n\n"
    "https://example.invalid/abcdefghijklm0123456789\n\n"
    "Repeat 日本語の句読点、そして 👩‍💻 が *e*&#x301;lan العربية ومنه 日本語の句読点。\n\n"
    "> Narrow *office* **AV** ~~To~~ [guide](https://example.invalid/guide)\n\n"
    "[bad](jav&#x61;script:test) ![spy](https://example.invalid/pixel)";
  for (int w=70;w<=510;w+=11) {
    assert(rf_markdown(&ref,mixed,w));
    mail_document_open(p,w,"Subject","Sender",mixed,RF_DOC_READY);
    assert(!p->mail.status && mail->doc->targets>0);
    same_geometry(mail->doc,&ref);
    for (int i=0;i<mail->doc->count;i++) {
      const RFMarkdownRun *r=mail->doc->runs+i;
      assert(!r->image && (!r->url || rf_external_link(r->url)));
    }
    mail_document_clear(mail);
  }
  rf_markdown_clear(&ref);
}

static int count_art_sql(unsigned type,void *context,void *stmt,void *sql)
{
  (void)type; (void)stmt;
  if (strstr(sql,"instr(d.assets")) ++*(int *)context;
  return 0;
}

static void paint_art(App *a,RFMarkdown *article,int visible)
{
  SDL_Rect area={0,0,320,6*RF_MD_LINE};
  rf_fill(a->renderer,area,(SDL_Color){0,0,0,255});
  rf_ui_begin(&a->ui,a->renderer,a->theme,++a->frame,8);
  int row=rec_header(a->pane)+article->runs[1].row;
  for (int i=0;i<6;i++) rec_draw(a,a->pane,row+i,0,i*RF_MD_LINE,320,RF_STATE_NORMAL);
  SDL_Rect sample={160,RF_MD_LINE+4,1,1};
  Uint32 pixel=0;
  assert(!SDL_RenderReadPixels(a->renderer,&sample,SDL_PIXELFORMAT_ARGB8888,&pixel,sizeof pixel));
  assert((pixel&0xffffff)==(visible ? 0xff0000u : 0));
}

static void check_reader_clip(App *a)
{
  Pane *p=a->pane;
  const char *body="One [visible link](https://example.invalid/guide)*italic tail*";
  mail_document_open(p,320,"Title","Sender",body,RF_DOC_READY);
  RFMarkdown *doc=p->mail.document.doc;
  assert(doc && doc->runs[1].x>1);
  SDL_Rect clip={20,80,doc->runs[1].x,24},restored;
  assert(!SDL_RenderSetClipRect(a->renderer,&clip));
  rf_ui_begin(&a->ui,a->renderer,a->theme,++a->frame,8);
  document_row(a,doc,0,20,80,280,NULL,NULL);
  assert(a->ui.misses==1 && doc->frame==a->frame && doc->box.x==20);
  SDL_RenderGetClipRect(a->renderer,&restored);
  assert(SDL_RectEquals(&restored,&clip));
  assert(!SDL_RenderSetClipRect(a->renderer,NULL));
  rf_ui_begin(&a->ui,a->renderer,a->theme,++a->frame,8);
  document_row(a,doc,0,20,80,280,NULL,NULL);
  assert(a->ui.misses==2 && rf_md_hit(doc,0,doc->runs[1].x)==1);
  rf_ui_purge(&a->ui);
  mail_document_clear(&p->mail.document);
}

static void check_rec_reader_authority(const char *operation)
{
  char path[]="build/rec-reader-auth-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && !close(fd));
  App *a=calloc(1,sizeof *a);
  assert(a && rf_store_open(&a->store,path)==SQLITE_OK && rf_noc_outbox_init(&a->store));
  RFStore writer;
  assert(rf_store_open(&writer,path)==SQLITE_OK);
  assert(!sqlite3_exec(writer.db,
    "INSERT INTO rec_sources VALUES(0,'" SRC "','News',1,0,100);"
    "INSERT INTO rec_items VALUES(0,'" ITEM "','" SRC "',100,'Story','','','','full','ref',0);"
    "INSERT INTO rec_bodies VALUES('ref','[Original](https://example.invalid/guide)',41);"
    "INSERT INTO documents VALUES(3,'" ITEM "','ref','',-1,'rf-md-1','ref',1,'" SRC "',41,'','[]','','')",
    NULL,NULL,NULL));
  a->window=SDL_CreateWindow("reader authority",0,0,320,568,SDL_WINDOW_HIDDEN);
  assert(a->window);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  assert(a->renderer);
  a->theme=&rf_after_hours;
  a->networked=1;
  Pane *p=a->pane=&a->panes[a->leaf=READER_DEPTH];
  p->screen=LIST; p->module=RF_REC; p->workspace=REC_READER;
  strcpy(p->thread,ITEM);
  layout(a,a->window);
  rec_prepare(a);
  RFMarkdown *doc=&p->rec.document;
  assert(p->rec.loaded && !strcmp(rf_md_copy(doc,0),"Original"));
  rf_ui_begin(&a->ui,a->renderer,a->theme,++a->frame,8);
  int y=list_top(a)+rec_header(p)*RF_MD_LINE;
  rec_draw(a,p,rec_header(p),0,y,a->width,RF_STATE_NORMAL);
  int x=doc->box.x+doc->runs[0].x+2;
  y+=RF_MD_LINE/2;
  int id=hit(a,x,y);
  assert(document_target(a,x,y,id).run==0 && doc->runs[0].url);

  unsigned opened=external_opens;
  document_press(a,x,y,id);
  assert(document_release(a,x,y,id) && p->tap.serial);
  document_tick(a,p->tap.when+DOCUMENT_DOUBLE_MS+1);
  assert(external_opens==opened+1); /* A current link still works. */
  document_copy(a,doc,0);
  char *text=SDL_GetClipboardText();
  assert(text && !strcmp(text,"Original"));
  SDL_free(text);
  assert(!SDL_SetClipboardText("unchanged"));

  document_press(a,x,y,id);
  assert(document_release(a,x,y,id) && p->tap.serial);
  /* A committed replacement can arrive before the body-revision wake. The
   * item and ref are unchanged, as are the catalog and its cursor. */
  assert(!sqlite3_exec(writer.db,"BEGIN; UPDATE rec_bodies SET body='Replacement' WHERE ref='ref';"
    "UPDATE documents SET revision='" CHILD "' WHERE owner='" ITEM "'; COMMIT",NULL,NULL,NULL));
  if (!strcmp(operation,"link")) {
    document_tick(a,p->tap.when+DOCUMENT_DOUBLE_MS+1);
    assert(external_opens==opened+1);
  } else if (!strcmp(operation,"copy")) {
    document_press(a,x,y,id);
    assert(document_release(a,x,y,id));
    text=SDL_GetClipboardText();
    assert(text && !strcmp(text,"unchanged"));
    SDL_free(text);
  } else {
    assert(!strcmp(operation,"layout"));
    ++a->sync.rec_body_revision;
    rec_prepare(a);
    assert(p->rec.loaded && !strcmp(rf_md_copy(doc,0),"Replacement"));
  }
  rf_markdown_clear(doc);
  rf_ui_purge(&a->ui);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(a->window);
  rf_store_close(&writer);
  rf_store_close(&a->store);
  assert(!unlink(path));
  free(a);
}

static int count_page_sql(unsigned kind,void *context,void *statement,void *text)
{
  (void)kind; (void)statement; (void)text;
  ++*(int *)context;
  return 0;
}

static void check_rec_prefetch_web(void)
{
  char path[]="build/rec-page-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && !close(fd));
  App *a=calloc(1,sizeof *a);
  assert(a && rf_store_open(&a->store,path)==SQLITE_OK && rf_noc_outbox_init(&a->store));
  RFStore writer;
  assert(rf_store_open(&writer,path)==SQLITE_OK);
  assert(!sqlite3_exec(writer.db,
    "INSERT INTO rec_sources VALUES(0,'show','Show',0,0,0);"
    "INSERT INTO rec_shows VALUES(0,'show','Show',1,1);"
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) VALUES(0,'test','show',10,'Episode',0)",
    NULL,NULL,NULL));
  RFListLoader ready={.lock=SDL_CreateMutex(),.state=PAGE_READY,.articles=2,.first=40,.n=64,.generation=1};
  assert(ready.lock);
  a->loader=&ready;
  Pane *p=a->pane=a->panes;
  p->generation=1;
  p->count=200;
  p->rec.n=64;
  p->rec.podcast=1;
  assert(rec_snapshot_read(&a->store,&p->rec.snapshot));
  ready.snapshot=p->rec.snapshot;
  strcpy(p->rec.rows[0].id,"old-window");
  strcpy(ready.rows.items[0].id,"replacement");
  assert(prefetch_page(a,(RFRange){64,70},2)==1 && !strcmp(p->rec.rows[0].id,"replacement"));
  p->rec.first=0;
  strcpy(p->rec.rows[0].id,"old-window");
  ready.state=PAGE_READY;
  assert(!sqlite3_exec(writer.db,"INSERT INTO rec_pending VALUES('test','newer',1,NULL)",NULL,NULL,NULL));
  assert(prefetch_page(a,(RFRange){64,70},2)==-1);
  assert(p->rec.first==0 && !strcmp(p->rec.rows[0].id,"old-window"));
  SDL_DestroyMutex(ready.lock);
  /* Exercise the real readonly worker, including a reversal in equal-date
   * records. The result must use the same offsets as a fresh model. */
  assert(!sqlite3_exec(writer.db,"DELETE FROM rec_pending; DELETE FROM rec_items WHERE id='test';"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<200) "
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) SELECT 0,printf('%064x',i),'show',10,'Episode',0 FROM n",
    NULL,NULL,NULL));
  a->loader=loader_open(path);
  assert(a->loader);
  strcpy(p->thread,"up-next");
  p->screen=LIST; p->workspace=REC_ITEMS; p->module=RF_REC;
  a->height=600; a->width=360; a->networked=1;
  rec_refresh_collection(a);
  assert(p->count==200 && p->rec.first==0 && p->rec.n==64);
  p->lv.bar=1;
  /* An unrelated commit must not invalidate the REC snapshot. */
  assert(rf_store_cursor_set(&writer,RF_MESS,"new-mess-cursor")==SQLITE_OK);
  const RFRange scroll[]={{56,63},{36,43}};
  for (size_t i=0;i<SDL_arraysize(scroll);++i) {
    int ui_statements=0;
    assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_STMT,count_page_sql,&ui_statements));
    assert(prefetch_page(a,scroll[i],2)==1);
    async_wait_ready(a->loader,0);
    assert(prefetch_page(a,scroll[i],2)==1);
    assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
    assert(ui_statements==0);
    assert(p->rec.first==(int)scroll[i].first-WIN_OVER);
    RFRecRow expect;
    assert(rec_collection_fetch(&a->store,&expect,1,p->thread,(int)scroll[i].first,(RFRecSeek){0},1)==1);
    assert(!strcmp(expect.id,p->rec.rows[scroll[i].first-p->rec.first].id));
  }
  /* A concurrent overlay changes offsets without changing the server cursor.
   * Do not merge rows from that snapshot into the viewport's old window. */
  int first=p->rec.first;
  RFRecRow old=p->rec.rows[0];
  assert(!sqlite3_exec(writer.db,"INSERT INTO rec_pending VALUES(printf('%064x',1),'played',1,NULL)",NULL,NULL,NULL));
  RFRange after={82,89};
  assert(prefetch_page(a,after,2)==1);
  async_wait_ready(a->loader,0);
  assert(prefetch_page(a,after,2)==1);
  assert(p->count==200 && p->rec.first==first && !strcmp(p->rec.rows[0].id,old.id));
  p->lv.pos=83*RF_CELL_HEIGHT;
  async_wait_ready(a->loader,0);
  rec_prepare(a);
  assert(p->count==199 && list_display_pos(a)==p->lv.pos);
  check_async_rows(a,"Episode",1);
  loader_close(a->loader);
  rf_store_close(&writer);
  rf_store_close(&a->store);
  assert(!unlink(path));
  free(a);
}

#include "rec_original_test.h"
#include "mess_menu_test.h"
#include "chat_motion_test.h"

// @relation(RF-SWT-REC-006, scope=line, role=Test)
int main(int argc,char **argv)
{
  if (argc==2 && !strcmp(argv[1],"--news-scopes")) {
    check_news_scope_scaling();
    check_news_deep_ties();
    return 0;
  }
  assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)==0);
  if (argc==2 && !strcmp(argv[1],"--startup-upgrade")) {
    check_upgrade_presentation(); SDL_Quit(); return 0;
  }
  if (argc==2 && !strcmp(argv[1],"--original-proof")) {
    check_original_button(0); SDL_Quit(); return 0;
  }
  if (argc==3 && !strcmp(argv[1],"--reader-authority")) {
    check_rec_reader_authority(argv[2]); SDL_Quit(); return 0;
  }
  if (argc==2 && !strcmp(argv[1],"--chat-motion")) {
    check_chat_motion(); SDL_Quit(); return 0;
  }
  if (argc==2 && !strcmp(argv[1],"--mess-menu")) {
    check_mess_menu(); SDL_Quit(); return 0;
  }
  assert(argc==1);
  const char *async=getenv("RF_REC_ASYNC_CASE");
  if (async) {
    if (!strcmp(async,"page")) {
      check_rec_prefetch_after_commit();
      check_rec_prefetch_snapshot();
      check_rec_pinned_ui();
      check_rec_prefetch_web();
    } else if (!strcmp(async,"moving-ready")) {
      check_rec_published_in_motion();
      check_rec_motion_without_ready();
      check_rec_settle_after_shrink();
      check_rec_stale_row_action();
      check_rec_wheel_bursts();
      check_rec_rebuild_snapshot(0);
      check_rec_rebuild_snapshot(1);
      check_rec_superseded_motion();
    } else if (!strcmp(async,"first-window")) check_rec_first_visible_window();
    else if (!strcmp(async,"fallback")) check_rec_fallback_motion();
    else if (!strcmp(async,"deep-probe")) check_rec_deep_probe();
    else if (!strcmp(async,"rebuild-snapshot")) {
      check_rec_rebuild_snapshot(0);
      check_rec_rebuild_snapshot(1);
    }
#ifdef RF_HELM_MEDIA
    else if (!strcmp(async,"cancel")) check_cancel_playlist();
    else if (!strcmp(async,"settings-start")) check_settings_before_storage();
    else if (!strcmp(async,"downloaded")) check_downloaded_snapshot();
    else if (!strcmp(async,"play-action")) check_rec_play_action();
#endif
    else assert(!"unknown REC case");
    SDL_Quit();
    return 0;
  }
#ifdef RF_HELM_MEDIA
  check_settings_before_storage();
  check_cancel_playlist();
  check_downloaded_snapshot();
  check_rec_play_action();
#endif
  check_upgrade_presentation();
  check_rec_prefetch_snapshot();
  check_rec_pinned_ui();
  check_rec_first_visible_window();
  check_rec_published_in_motion();
  check_rec_motion_without_ready();
  check_rec_fallback_motion();
  check_rec_deep_probe();
  check_rec_settle_after_shrink();
  check_rec_stale_row_action();
  check_rec_wheel_bursts();
  check_rec_rebuild_snapshot(0);
  check_rec_rebuild_snapshot(1);
  check_rec_superseded_motion();
  check_original_button(1);
  check_rec_reader_authority("link");
  check_rec_reader_authority("copy");
  check_rec_reader_authority("layout");
  App *a=calloc(1,sizeof *a); assert(a);
  a->pane=a->panes; a->networked=1;
  a->window=SDL_CreateWindow("rec",0,0,360,600,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  a->theme=&rf_after_hours; layout(a,a->window);
  /* First registered event is SDL_USEREVENT. A connected list-loader
   * redraw must not swallow a targeted native keyboard layout event. */
  RFListLoader loader={.wake=SDL_USEREVENT};
  a->loader=&loader;
  a->keyboard_fraction=0.25;
  SDL_Event wake={.type=SDL_USEREVENT};
  input(a,a->window,&wake);
  assert(a->height==600);
  wake.user.data1=a;
  input(a,a->window,&wake);
  assert(a->height==450);
  a->keyboard_fraction=0;
  input(a,a->window,&wake);
  assert(a->height==600);
  a->loader=NULL;
  check_mess_menu();
  check_chat_motion();
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK && rf_noc_outbox_init(&a->store));
  check_floor_preview(a);
  check_history_states(a);
  layout(a,a->window);
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_sources VALUES(0,'" SRC "','News',1,0,100);"
    "INSERT INTO rec_items VALUES(0,'" ITEM "','" SRC "',100,'Story','Author','','','full','ref',0);"
    "INSERT INTO rec_bodies VALUES('ref','# Hello',7);INSERT INTO rec_state VALUES(0,'configured',NULL)",NULL,NULL,NULL)==SQLITE_OK);
  SDL_Rect rec=card_box(a,2), mess=card_box(a,0), floor=card_box(a,1);
  assert(abs(rec.h-mess.h)<=1 && abs(rec.h-floor.h)<=1 && floor.y+floor.h<rec.y);
  assert(hit(a,rec.x+20,rec.y+10)==ELEM_REC);
  for (int dark=0;dark<2;++dark) {
    const RFTheme *theme=dark ? &rf_after_hours : &rf_cleanroom;
    /* Atlas slots are populated on demand, including on a theme change. */
    rf_factory_draw(&a->factory,a->renderer,theme,RF_ROOM_MESS,mess,24);
    rf_factory_draw(&a->factory,a->renderer,theme,RF_ROOM_FLOOR,floor,24);
    rf_factory_draw(&a->factory,a->renderer,theme,RF_ROOM_REC,rec,24);
    SDL_Surface *atlas=a->factory.surface;
    assert(atlas && atlas->h==RF_ROOM_COUNT*460);
    size_t bytes=(size_t)atlas->pitch*460;
    const char *rooms=atlas->pixels;
    assert(memcmp(rooms,rooms+2*bytes,bytes) && memcmp(rooms+bytes,rooms+2*bytes,bytes));
  }
  rf_factory_clear(&a->factory);
  activate_control(a,ELEM_REC);
#ifdef RF_HELM_MEDIA
  prepare_rows(a);
  assert(a->pane->media->badges[0]==1 && !a->pane->media->badges[1]);
  assert(media_open(a,LINK_REC_NEWS,NULL,RF_MEDIA_ITEMS,NULL,NULL));
#endif
  prepare_rows(a);
  assert(a->pane->module==RF_REC && a->pane->count==3);
  SDL_Rect bar=toolbar_box(a);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS+1); prepare_rows(a);
  assert(a->pane->count==1);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(a->pane->workspace==REC_READER && a->pane->rec.document.count);
  // @relation(RF-SW-TEST-HELM-DOC-011, scope=range_start, role=Test)
  char caption[RF_TITLE_SIZE];
  View view=live_view(a);
  assert(!strcmp(pane_heading(a,&view,caption),"Story"));
  assert(!strstr(a->pane->rec.status,"Offline"));
  RFMarkdown *article=&a->pane->rec.document;
  assert(!article->blocks[0].heading && !strcmp(rf_md_copy(article,0),"# Hello"));
  assert(sqlite3_exec(a->store.db,"UPDATE rec_bodies SET body='# Hello\n\n![Tea](rec:" SRC ")';"
    "INSERT INTO documents VALUES(3,'" ITEM "','ref','',-1,'rf-md-1','ref',1,'',0,'','[\"" SRC "\"]','','')",
    NULL,NULL,NULL)==SQLITE_OK);
  rec_reader(a,a->pane);
  assert(article->blocks[0].heading==1 && article->runs[1].image);
  assert(!rf_media_key_of(a->media_key[0],MEDIA_KEY_SIZE,ITEM,"rec:ref:" SRC,-1));
  a->media_tex[0]=SDL_CreateTexture(a->renderer,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_STATIC,1,1);
  Uint32 red=0xff0000ff;
  assert(a->media_tex[0] && !SDL_UpdateTexture(a->media_tex[0],NULL,&red,sizeof red));
  a->media_w[0]=a->media_h[0]=1;
  article->runs[1].texture=1;
  int art_sql=0;
  assert(!sqlite3_trace_v2(a->store.db,SQLITE_TRACE_STMT,count_art_sql,&art_sql));
  paint_art(a,article,1);
  assert(art_sql==1); /* Six slices, one paint-time authority check. */
  assert(!sqlite3_trace_v2(a->store.db,0,NULL,NULL));
  /* The prepared slot is only a hint: re-check recycled and revoked art
   * even on an outgoing frame that does not prepare the old pane again. */
  a->media_key[0][0]=0;
  paint_art(a,article,0);
  assert(!rf_media_key_of(a->media_key[0],MEDIA_KEY_SIZE,ITEM,"rec:ref:" SRC,-1));
  assert(sqlite3_exec(a->store.db,"UPDATE documents SET assets='[]'",NULL,NULL,NULL)==SQLITE_OK);
  paint_art(a,article,0);
  SDL_DestroyTexture(a->media_tex[0]); a->media_tex[0]=NULL;
  // @relation(RF-SW-TEST-HELM-DOC-011, scope=range_end)
  char url[RF_URL_SIZE]; assert(navigation_url(a->pane,url) && !strcmp(url,"/rec/items/" ITEM));
  int queued,unknown,failed;
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==1);
  activate_control(a,ELEM_REC_READ);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==2);
  activate_control(a,ELEM_BACK);assert(a->pane->workspace==REC_ITEMS);
  /* Reopening a cached article is an intentional read even while offline. */
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(a->pane->rec.seen && a->pane->rec.loaded);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==3);
  activate_control(a,ELEM_REC_READ);
  activate_control(a,ELEM_BACK); activate_control(a,ELEM_BACK);
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_folders VALUES(0,'" SRC "','parent','日本',''),"
    "(0,'" SRC "','" CHILD "','News','parent');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<5000) "
    "INSERT INTO rec_items SELECT 0,printf('%064x',i),'" SRC "',100,'Story','','','','full','ref',0 FROM n",NULL,NULL,NULL)==SQLITE_OK);
  rec_invalidate(a); prepare_rows(a);
  assert(a->pane->count==5 && a->pane->rec.rows[0].unread==5001);
  assert(!strcmp(a->pane->rec.rows[2].title,"日本") && !strcmp(a->pane->rec.rows[3].title,"日本 / News"));
  assert(a->pane->rec.rows[3].unread==5001);
  assert(rf_store_cursor_set(&a->store,RF_REC,"00000000-0000-0000-0000-000000000001:9")==SQLITE_OK);
  activate_control(a,ELEM_ROWS+3);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_REC_READ);
  a->pane->lv.pos=4000*60; prepare_rows(a);
  assert(a->pane->count==5001 && a->pane->rec.n<=RF_PAGE_MAX);
  assert(rec_position(&a->store,CHILD,a->pane->rec.rows[4000-a->pane->rec.first].id)==4000);
  assert(sqlite3_exec(a->store.db,"UPDATE rec_items SET stamp=200 WHERE id='" ITEM "'",NULL,NULL,NULL)==SQLITE_OK);
  ++a->sync.rec_revision; prepare_rows(a);
  assert(a->pane->lv.pos==4001*60);
  activate_control(a,ELEM_BACK);
  check_collections(a);
  check_podcasts(a);
  /* Offline thread navigation uses native membership, not subjects or the
   * current mailbox. The original placement remains the only write target. */
  a->pane=&a->panes[a->leaf=READER_DEPTH];
  Pane *p=a->pane;
  p->module=RF_MESS; p->screen=LIST; p->workspace=MAIL_READ;
  p->mail.local=1;
  p->mail.query=(RFMailQuery){.kind=MAIL_READ,.account="a",.folder="f",.key="id"};
  assert(!sqlite3_exec(a->store.db,
    "CREATE TABLE mail_pages(k,a,f,old);CREATE TABLE mail_items(page,id,title,subtitle,ref);"
    "CREATE TABLE mail_bodies(ref,body,html);CREATE TABLE mail_thread_members(a,root,pos,f,id);"
    "CREATE TABLE mail_parts(a,f,id,ref,parts);"
    "INSERT INTO mail_parts VALUES('a','g','id','','[{\"id\":\"1\",\"name\":\"log\"}]');"
    "INSERT INTO mail_thread_members VALUES('a','id',1,'f','id'),('a','id',2,'g','id');"
    "INSERT INTO documents VALUES(4,'a','id','f',-1,'rf-md-1','',1,'',0,'**One**','[]','Subject',''),"
    "(4,'a','id','g',-1,'rf-md-1','',1,'',0,'**Two**','[]','Re: 日本語','')",NULL,NULL,NULL));
  p->mail.local=0;
  activate_control(a,ELEM_MAIL_THREAD);
  assert(!p->mail.query.thread && !p->mail.loading);
  p->mail.local=1;
  assert(hit(a,30,footer_top(a)+15)==ELEM_MAIL_THREAD);
  activate_control(a,ELEM_MAIL_THREAD);
  assert(p->mail.loading && a->mail_pending==p && enqueued.kind==MAIL_READ && enqueued.thread==1);
  assert(!strcmp(enqueued.account,"a") && !strcmp(enqueued.key,"id"));
  strcpy(a->outcome_buf,"MAIL CACHED");
  mail_complete(a,0);
  assert(p->mail.query.thread==1 && !mail_writable(a,p) && !p->mail.status);
  /* A thread may omit metadata when its acquisition deadline expires.
   * Only the selected native placement gets one follow-up exact read. */
  assert(p->mail.loading && !enqueued.thread && !strcmp(enqueued.folder,"f") && !strcmp(enqueued.key,"id"));
  mail_complete(a,0);
  assert(!p->mail.loading && !p->mail.document.parts_known);
  assert(!sqlite3_exec(a->store.db,"INSERT INTO mail_parts VALUES('a','f','id','','[]')",NULL,NULL,NULL));
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"One"));
  view=live_view(a);
  assert(!strcmp(pane_heading(a,&view,caption),"Subject") && !strcmp(caption,"1 of 2"));
  activate_control(a,ELEM_MAIL_NEXT);
  assert(!strcmp(pane_heading(a,&view,caption),"Re: 日本語") && !strcmp(caption,"2 of 2"));
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"Two"));
  assert(navigation_url(p,url) && !strcmp(url,"/mess/mail/a/g/id"));
  assert(p->mail.document.part_count==1 && !opening);
  int row=p->mail.document.header_rows-2;
  int action=hit(a,32,list_top(a)+row*MAIL_LINE_HEIGHT+8);
  assert(action>=ELEM_ROWS);
  activate_control(a,action);
  assert(opening && !strcmp(opening->target.folder,"g") && !strcmp(opening->part,"1"));
  opening->data=(unsigned char *)strdup("%PDF-1.4");
  opening->length=8; opening->external=1;
  mail_finished(a,opening); free(opening->data); free(opening); opening=NULL;
  assert(handed==1 && !pane_layer(p));
  activate_control(a,action);
  assert(handed==2 && !opening && !pane_layer(p));
  activate_control(a,action);
  assert(opening);
  opening->data=(unsigned char *)strdup("<script>**plain**");
  mail_finished(a,opening); free(opening); opening=NULL;
  assert(pane_layer(p)==PRESENT_TEXT && !strcmp(p->reader.text,"<script>**plain**"));
  activate_control(a,ELEM_CLOSE_TEXT);
  activate_control(a,action);
  assert(opening);
  opening->data=malloc(RF_FILE_PAGE+20);
  memset(opening->data,'z',RF_FILE_PAGE-1);
  strcpy((char *)opening->data+RF_FILE_PAGE-1,"あ!\n\t**literal**");
  mail_finished(a,opening); free(opening); opening=NULL;
  assert(p->reader.pages==2 && strlen(p->reader.text)==RF_FILE_PAGE-1);
  activate_control(a,ELEM_FILE_NEXT);
  assert(!strcmp(p->reader.text,"あ!\n\t**literal**"));
  reader_scroll(&p->reader,320,480,0);
  assert(!p->reader.doc.targets && !strcmp(p->reader.doc.text,p->reader.text));
  activate_control(a,ELEM_FILE_PREV);
  assert(p->reader.page==0);
  activate_control(a,ELEM_CLOSE_TEXT);
  activate_control(a,action);
  assert(opening);
  /* Force a texture refusal with zero height. Only original bytes may escape. */
  opening->data=calloc(4,4); opening->width=2;
  opening->original=(unsigned char *)strdup("\xff\xd8\xff\xd9"); opening->length=4;
  mail_finished(a,opening);
  assert(handed==3 && !pane_layer(p) && !opening->data);
  free(opening->original); free(opening); opening=NULL;
  activate_control(a,action);
  assert(opening);
  opening->data=calloc(4,4); opening->width=opening->height=2;
  mail_finished(a,opening); free(opening->data); free(opening); opening=NULL;
  assert(pane_layer(p)==PRESENT_PHOTO && p->mail.image);
  check_photo_zoom(a);
  strcpy(p->photo,"chat"); check_photo_zoom(a);
  activate_control(a,action);
  assert(opening);
  activate_control(a,ELEM_MAIL_PREV);
  opening->external=1; opening->length=4;
  opening->data=(unsigned char *)strdup("late"); mail_finished(a,opening);
  assert(handed==3);
  assert(!pane_layer(p)); free(opening->data); free(opening); opening=NULL;
  activate_control(a,ELEM_MAIL_NEXT);
  activate_control(a,ELEM_MAIL_PREV);
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"One"));
  assert(!sqlite3_exec(a->store.db,"DELETE FROM mail_thread_members",NULL,NULL,NULL));
  p->mail.loading=1;
  a->mail_pending=p;
  strcpy(a->outcome_buf,"MAIL FAILED");
  mail_complete(a,0);
  assert(p->mail.status && !p->mail.document.doc && p->count==1);
  activate_control(a,ELEM_MAIL_THREAD);
  assert(!p->mail.query.thread && mail_writable(a,p) && !p->mail.status);
  assert(p->mail.loading && a->mail_pending==p && !enqueued.thread);
  mail_complete(a,0);
  assert(p->mail.cached_only && !strcmp(rf_md_copy(p->mail.document.doc,0),"One"));
  assert(!strcmp(pane_heading(a,&view,caption),"Subject") && !*caption);
  assert(!sqlite3_exec(a->store.db,"UPDATE documents SET markdown='Revised' WHERE module=4 AND box='f'",NULL,NULL,NULL));
  a->panes[READER_DEPTH-1].mail.revision=1;
  mail_updates(a);
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"Revised"));
  assert(!sqlite3_exec(a->store.db,"DELETE FROM documents WHERE module=4",NULL,NULL,NULL));
  a->panes[READER_DEPTH-1].mail.revision=2;
  mail_updates(a);
  assert(!p->mail.document.doc && p->mail.status);
  assert(!strcmp(pane_heading(a,&view,caption),"Message") && !*caption);
  /* Offline upgrade, then the metadata/body gap: HTML is never a fallback. */
  assert(!sqlite3_exec(a->store.db,
    "INSERT INTO mail_pages VALUES('page','a','f',0);"
    "INSERT INTO mail_items VALUES('page','id','Title','','old');"
    "INSERT INTO mail_bodies VALUES('old','','<p>unsafe</p>')",NULL,NULL,NULL));
  for (int gap=0;gap<2;++gap) {
    if (gap) assert(!sqlite3_exec(a->store.db,
      "UPDATE mail_bodies SET body=NULL,html=''",NULL,NULL,NULL));
    assert(mail_project(a,p,0));
    RFMarkdown *doc=p->mail.document.doc;
    assert(doc && !strcmp(doc->text,"Reconnect to download this message"));
    assert(!rf_md_copy(doc,0));
  }
  mail_document_open(p,a->width,"Title","","",RF_DOC_UNAVAILABLE);
  assert(!strcmp(p->mail.document.doc->text,"Body unavailable"));
  check_reading_layout(a);
  check_reader_clip(a);
  mail_cleanup(&p->mail);
  for (int i=0;i<=READER_DEPTH;++i) rf_markdown_clear(&a->panes[i].rec.document);
  check_floor_notified(a->window,a->renderer);
  rf_store_close(&a->store); SDL_DestroyRenderer(a->renderer); SDL_DestroyWindow(a->window); free(a);
  check_news_scope_scaling();
  check_news_deep_ties();
  check_rec_prefetch_after_commit();
  check_rec_prefetch_web();
  SDL_Quit();
  puts("rec-view-test ok");
}
