#define SDL_MAIN_HANDLED
#ifndef RF_NOC_CLIENT
#define RF_NOC_CLIENT 1
#endif
#include <SDL.h>
#include <assert.h>
/* Capture the shared UI's worker request without starting a network client. */
#define rf_noc_worker_mail capture_mail
#define main helm_main
#include "../shared/main.c"
#undef main
#undef rf_noc_worker_mail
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
/* Check the section boundary even when the first feed starts a new window.
 * Measure actual painted pixels: the raster may be wider than the digits. */
static int count_edge(App *a,int row,int divider)
{
  SDL_Rect rect={0,0,360,60};
  rf_fill(a->renderer,rect,a->theme->soot);
  rec_draw(a,a->pane,row,0,0,360,RF_STATE_NORMAL);
  Uint32 pixels[60][360];
  assert(!SDL_RenderReadPixels(a->renderer,&rect,SDL_PIXELFORMAT_ARGB8888,pixels,sizeof pixels[0]));
  /* Ordinary separators start at the title; only the section divider spans the icon slot. */
  assert(pixels[0][90]!=pixels[0][0]);
  assert((pixels[0][34]!=pixels[0][0])==divider);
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
  assert(a->pane->count==10 && v->n==10);
  const char *ids[]={"all","unread","history","parent",CHILD,"a","b","f",SRC,"z"};
  for (int i=0;i<10;i++) assert(!strcmp(v->rows[i].id,ids[i]));
  assert(!*v->rows[5].sub && !*v->rows[3].sub);
  assert(!strcmp(v->rows[7].sub,"Feed unavailable"));
  rf_ui_begin(&a->ui,a->renderer,a->theme,1,100);
  int edge=count_edge(a,4,0); /* 5001 unread */
  assert(edge>300 && a->ui.icons[RF_ICON_FOLDER]);
  for (int i=0;i<3;++i) assert(count_edge(a,i,0)==edge);
  assert(a->ui.icons[RF_ICON_NEWS] && a->ui.icons[RF_ICON_DOT] && a->ui.icons[RF_ICON_CLOCK]);
  rec_window(&a->store,v,"",5);
  assert(count_edge(a,5,1)==edge); /* 0 unread */
  assert(count_edge(a,6,0)==edge);
  rec_window(&a->store,v,"",8);
  assert(count_edge(a,8,0)==edge);
  rf_ui_purge(&a->ui);
}

// @relation(RF-SWT-REC-006, scope=line, role=Test)
int main(void)
{
  assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)==0);
  App *a=calloc(1,sizeof *a); assert(a);
  a->pane=a->panes; a->networked=a->writable=1;
  a->window=SDL_CreateWindow("rec",0,0,360,600,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  a->theme=&rf_after_hours; layout(a,a->window);
  assert(rf_store_open(&a->store,":memory:")==SQLITE_OK && rf_noc_outbox_init(&a->store));
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_sources VALUES(0,'" SRC "','News',1,0,100);"
    "INSERT INTO rec_items VALUES(0,'" ITEM "','" SRC "',100,'Story','Author','','','full','ref',0);"
    "INSERT INTO rec_bodies VALUES('ref','# Hello',7);INSERT INTO rec_state VALUES(0,'configured',NULL)",NULL,NULL,NULL)==SQLITE_OK);
  SDL_Rect rec=card_box(a,2), mess=card_box(a,0), floor=card_box(a,1);
  assert(abs(rec.h-mess.h)<=1 && abs(rec.h-floor.h)<=1 && floor.y+floor.h<rec.y);
  assert(hit(a,rec.x+20,rec.y+10)==ELEM_REC);
  for (int dark=0;dark<2;++dark) {
    const RFTheme *theme=dark ? &rf_after_hours : &rf_cleanroom;
    rf_factory_draw(&a->factory,a->renderer,theme,2,rec,24);
    SDL_Surface *atlas=a->factory.surface;
    assert(atlas && atlas->h==3*460);
    size_t bytes=(size_t)atlas->pitch*460;
    const char *rooms=atlas->pixels;
    assert(memcmp(rooms,rooms+2*bytes,bytes) && memcmp(rooms+bytes,rooms+2*bytes,bytes));
  }
  rf_factory_clear(&a->factory);
  activate_control(a,ELEM_REC); prepare_rows(a);
  assert(a->pane->module==RF_REC && a->pane->count==4);
  SDL_Rect bar=toolbar_box(a);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS+1); prepare_rows(a);
  assert(a->pane->count==1);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_NONE);
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(a->pane->workspace==REC_READER && a->pane->rec.document.count);
  // @relation(RF-SW-TEST-HELM-DOC-011, scope=range_start, role=Test)
  RFMarkdown *article=&a->pane->rec.document;
  assert(!article->blocks[0].heading && !strcmp(rf_md_copy(article,0),"# Hello"));
  assert(sqlite3_exec(a->store.db,"UPDATE rec_bodies SET body='# Hello\n\n![Tea](rec:" SRC ")';"
    "INSERT INTO documents VALUES(3,'" ITEM "','ref','',-1,'rf-md-1','ref',1,'',0,'','[\"" SRC "\"]','','')",
    NULL,NULL,NULL)==SQLITE_OK);
  rec_reader(a,a->pane);
  assert(article->blocks[0].heading==1 && article->runs[1].image);
  assert(sqlite3_exec(a->store.db,"UPDATE documents SET assets='[]'",NULL,NULL,NULL)==SQLITE_OK);
  /* Recycled textures must also be checked on outgoing frames. */
  assert(!rf_media_key_of(a->media_key[0],MEDIA_KEY_SIZE,ITEM,"rec:ref:" SRC,-1));
  a->media_tex[0]=SDL_CreateTexture(a->renderer,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_STATIC,1,1);
  assert(a->media_tex[0] && rec_cached_picture(a,a->pane,"rec:" SRC,0)<0);
  SDL_DestroyTexture(a->media_tex[0]); a->media_tex[0]=NULL;
  // @relation(RF-SW-TEST-HELM-DOC-011, scope=range_end)
  char url[RF_URL_SIZE]; assert(navigation_url(a->pane,url) && !strcmp(url,"/rec/items/" ITEM));
  int queued,unknown,failed;
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==1);
  activate_control(a,ELEM_REC_READ);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==2);
  activate_control(a,ELEM_BACK);assert(a->pane->workspace==REC_ITEMS);
  a->writable=0;
  activate_control(a,ELEM_ROWS); prepare_rows(a);
  assert(!a->pane->rec.seen && a->pane->rec.loaded);
  assert(rf_store_outbox_counts(&a->store,&queued,&unknown,&failed)==SQLITE_OK && queued==2);
  activate_control(a,ELEM_BACK); activate_control(a,ELEM_BACK);
  assert(sqlite3_exec(a->store.db,"INSERT INTO rec_folders VALUES(0,'" SRC "','parent','日本',''),"
    "(0,'" SRC "','" CHILD "','News','parent');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<5000) "
    "INSERT INTO rec_items SELECT 0,printf('%064x',i),'" SRC "',100,'Story','','','','full','ref',0 FROM n",NULL,NULL,NULL)==SQLITE_OK);
  rec_invalidate(a); prepare_rows(a);
  assert(a->pane->count==6 && a->pane->rec.rows[0].unread==5001);
  assert(!strcmp(a->pane->rec.rows[3].title,"日本") && !strcmp(a->pane->rec.rows[4].title,"日本 / News"));
  assert(a->pane->rec.rows[4].unread==5001);
  a->writable=1;
  activate_control(a,ELEM_ROWS+4);
  assert(hit(a,bar.x+10,bar.y+10)==ELEM_REC_READ);
  a->pane->lv.pos=4000*60; prepare_rows(a);
  assert(a->pane->count==5001 && a->pane->rec.n<=RF_PAGE_MAX);
  assert(rec_position(&a->store,CHILD,a->pane->rec.rows[4000-a->pane->rec.first].id)==4000);
  assert(sqlite3_exec(a->store.db,"UPDATE rec_items SET stamp=200 WHERE id='" ITEM "'",NULL,NULL,NULL)==SQLITE_OK);
  ++a->sync.rec_revision; prepare_rows(a);
  assert(a->pane->lv.pos==4001*60);
  activate_control(a,ELEM_BACK);
  check_collections(a);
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
    "INSERT INTO mail_thread_members VALUES('a','id',1,'f','id'),('a','id',2,'g','id');"
    "INSERT INTO documents VALUES(4,'a','id','f',-1,'rf-md-1','',1,'',0,'**One**','[]','Subject',''),"
    "(4,'a','id','g',-1,'rf-md-1','',1,'',0,'**Two**','[]','Subject','')",NULL,NULL,NULL));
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
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"One"));
  activate_control(a,ELEM_MAIL_NEXT);
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"Two"));
  assert(navigation_url(p,url) && !strcmp(url,"/mess/mail/a/g/id"));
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
  assert(!sqlite3_exec(a->store.db,"UPDATE documents SET markdown='Revised' WHERE module=4 AND box='f'",NULL,NULL,NULL));
  a->panes[READER_DEPTH-1].mail.revision=1;
  mail_updates(a);
  assert(!strcmp(rf_md_copy(p->mail.document.doc,0),"Revised"));
  assert(!sqlite3_exec(a->store.db,"DELETE FROM documents WHERE module=4",NULL,NULL,NULL));
  a->panes[READER_DEPTH-1].mail.revision=2;
  mail_updates(a);
  assert(!p->mail.document.doc && p->mail.status);
  mail_cleanup(&p->mail);
  for (int i=0;i<=READER_DEPTH;++i) rf_markdown_clear(&a->panes[i].rec.document);
  rf_store_close(&a->store); SDL_DestroyRenderer(a->renderer); SDL_DestroyWindow(a->window); free(a); SDL_Quit();
  puts("rec-view-test ok");
}
