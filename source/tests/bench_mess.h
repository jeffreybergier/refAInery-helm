/* Offline MESS chat, replies and mail projections. */
#define BENCH_MESS_ROOM "bench-mess-001"
#define BENCH_MESS_ROOT "bench-quote-root"
#define BENCH_MESS_REPLY "bench-chat-reply"
#define BENCH_MESS_ROOM_TITLE "Synthetic observatory crew"
#define BENCH_QUOTE "Check the east ridge before recording samples."
#define BENCH_REPLY "East ridge checked; the instruments are ready."
#define BENCH_SUBJECT "Synthetic mail 001: Ridge survey"
#define BENCH_MAIL_HEAD "Observatory dispatch"
#define BENCH_MAIL_TAIL "End of synthetic dispatch M31"
enum { BENCH_ROOMS=192, BENCH_CHAT=128, BENCH_REPLIES=24, BENCH_MAIL=64 };

static int bench_mess_seed(RFStore *store)
{
  char *sql=sqlite3_mprintf(
    "BEGIN;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT OR REPLACE INTO threads(module,id,time,title,provider,kind,unread) "
    "SELECT 1,printf('bench-mess-%%03d',i),1704153600-i,"
    "CASE WHEN i=1 THEN '" BENCH_MESS_ROOM_TITLE "' ELSE printf('Synthetic conversation %%03d',i) END,"
    "'imessage','group',i%%3=0 FROM n;"
    "DELETE FROM reading WHERE module=1 AND thread='" BENCH_MESS_ROOM "';"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-2) "
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,from_me) "
    "SELECT 1,'" BENCH_MESS_ROOM "',printf('bench-chat-%%03d',i),1704067200+i,"
    "CASE WHEN i%%2 THEN 'Observer' ELSE 'Survey crew' END,"
    "printf('Shift %%03d: Log the readings at ridge marker %%03d.',i,i*7),i%%2 FROM n;"
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body) VALUES"
    "(1,'" BENCH_MESS_ROOM "','" BENCH_MESS_ROOT "',1704067500,'Survey crew','" BENCH_QUOTE "'),"
    "(1,'" BENCH_MESS_ROOM "','" BENCH_MESS_REPLY "',1704067501,'Observer','" BENCH_REPLY "');"
    "INSERT OR REPLACE INTO entry_meta(module,thread,id,thread_root,reply_to) VALUES"
    "(1,'" BENCH_MESS_ROOM "','" BENCH_MESS_REPLY "','" BENCH_MESS_ROOT "','" BENCH_MESS_ROOT "');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO thread_replies(module,thread,root,id,time,author,body) "
    "SELECT 1,'" BENCH_MESS_ROOM "','" BENCH_MESS_ROOT "',printf('bench-reply-%%03d',i),1704067200+i,"
    "'Survey crew',printf('Synthetic reply %%03d: verifying ridge measurements.',i) FROM n;"
    "INSERT OR REPLACE INTO thread_replies(module,thread,root,id,time,author,body) VALUES"
    "(1,'" BENCH_MESS_ROOM "','" BENCH_MESS_ROOT "','" BENCH_MESS_REPLY "',1704067501,'Observer','" BENCH_REPLY "');"
    /* Subset of the worker schema read by rf_mail_cached. No worker is started. */
    "CREATE TABLE IF NOT EXISTS mail_catalog(a,f,title,role,PRIMARY KEY(a,f));"
    "CREATE TABLE IF NOT EXISTS mail_pages(k PRIMARY KEY,a,f,pos,archive,ready,old);"
    "CREATE TABLE IF NOT EXISTS mail_items(page,id,title,subtitle,ref,PRIMARY KEY(page,id));"
    "CREATE TABLE IF NOT EXISTS mail_ack(page,id,state,until,PRIMARY KEY(page,id));"
    "CREATE TABLE IF NOT EXISTS mail_bodies(ref PRIMARY KEY,body,html);"
    "INSERT OR REPLACE INTO mail_catalog VALUES('bench-account','','Survey mail','readonly'),"
    "('bench-account','bench-inbox','Survey inbox','inbox'),('bench-account','bench-archive','Survey archive','archive');"
    "INSERT OR REPLACE INTO mail_pages VALUES('bench-envelope-page','bench-account','bench-inbox',0,0,1,0);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT OR REPLACE INTO mail_items SELECT 'bench-envelope-page',printf('bench-envelope-%%03d',i),"
    "printf('Synthetic mail %%03d: Ridge survey',i),'Unread  2024-01-02  Survey crew',printf('bench-mail-%%03d',i) FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<48),"
    "body(md) AS (SELECT '# " BENCH_MAIL_HEAD "'||char(10,10)||group_concat("
    "printf('**Dispatch %%02d:** verify the samples left by the prior shift at marker %%03d.',i,i*3),char(10,10))"
    "||char(10,10)||'" BENCH_MAIL_TAIL "' FROM n) "
    "INSERT OR REPLACE INTO documents SELECT 4,'bench-account',id,'bench-inbox',-1,'rf-md-1',ref,1,'',"
    "length(md),md,'[]',title,subtitle FROM mail_items,body WHERE page='bench-envelope-page' AND id='bench-envelope-001';"
    "COMMIT;",BENCH_ROOMS,BENCH_CHAT,BENCH_REPLIES,BENCH_MAIL);
  int ok=sql && bench_sql(store,sql);
  sqlite3_free(sql);
  return ok;
}

static int bench_mess_menu(App *app)
{ return app->pane->module==RF_MESS && app->pane->workspace==MESS_MENU && app->pane->count==CHAT_DESTINATIONS+2; }

static int bench_mess_list(App *app)
{
  const Pane *p=app->pane;
  if (p->module!=RF_MESS || p->workspace!=CHAT_LIST || p->screen!=LIST || p->count!=BENCH_ROOMS) return 0;
  RFRange rows=bench_visible_rows(app);
  if (!bench_window_contains(rows,p->win_first,p->win_n)) return 0;
  const RFThread *r=p->win_threads+(rows.first-(size_t)p->win_first);
  return rows.first ? !strncmp(r->title,"Synthetic conversation ",23) : !strcmp(r->title,BENCH_MESS_ROOM_TITLE);
}

static int bench_mess_timeline(App *app,int replies)
{
  const Pane *p=app->pane;
  if (p->module!=RF_MESS || p->screen!=DETAIL || strcmp(p->thread,BENCH_MESS_ROOM) ||
      strcmp(p->title,BENCH_MESS_ROOM_TITLE) || p->count!=(replies ? BENCH_REPLIES : BENCH_CHAT) ||
      strcmp(p->view_root,replies ? BENCH_MESS_ROOT : "")) return 0;
  RFRange span=rf_rows_span(RF_ROWS_ENTRIES,(size_t)p->count,bench_visible_rows(app));
  if (!bench_window_contains(span,p->win_first,p->win_n)) return 0;
  const RFEntry *e=p->win_entries+(span.first-(size_t)p->win_first);
  return e->text[0] && !strncmp(e->id,"bench-",6) && p->lv.measured>0;
}

static int bench_mess_chat(App *app) { return bench_mess_timeline(app,0); }
static int bench_mess_thread(App *app) { return bench_mess_timeline(app,1); }

static int bench_mess_reply_point(App *app,SDL_Rect *out)
{
  const Pane *p=app->pane;
  const RFListView *v=&p->lv;
  for (int j=0;j<p->win_n;j++) {
    const RFEntry *e=&p->win_entries[j];
    if (strcmp(e->id,BENCH_MESS_REPLY)) continue;
    long row=p->count-1-p->win_first-j, slot=row-v->first;
    if (slot<0 || slot>=v->measured) return 0;
    SDL_Rect clip={0,list_top(app),app->width,list_height(app)};
    int y=clip.y+rf_list_y(v,row,row_height(app))-(int)v->pos;
    SDL_Rect bubble=chat_bubble(v,(int)slot,e->from_me,app->width,y);
    return SDL_IntersectRect(&clip,&bubble,out);
  }
  return 0;
}

static int bench_mess_body(App *app)
{
  const RFReader *r=&app->pane->reader;
  return bench_mess_chat(app) && !strcmp(r->selection,BENCH_MESS_REPLY) &&
    !strcmp(r->quote,BENCH_MESS_ROOT) && r->text && !strcmp(r->text,BENCH_REPLY) &&
    r->doc.frame==app->frame && READER_TOP+RF_MD_LINE+app->pane->presentation.offset<=app->height;
}

static int bench_mess_quote(App *app)
{
  const Pane *p=app->pane;
  return bench_mess_chat(app) && !strcmp(p->reply_root,BENCH_MESS_ROOT) &&
    !strcmp(p->reply_author,"Survey crew") && !strcmp(p->reply_body,BENCH_QUOTE) &&
    sheet_bounds(app).y+115+p->presentation.offset<=app->height;
}

static int bench_mail_row(App *app,RFWorkspace workspace,int count,const char *title)
{
  const Pane *p=app->pane;
  const RFMailView *m=&p->mail;
  RFRange rows=bench_visible_rows(app);
  return p->module==RF_MESS && p->workspace==workspace && m->count==count &&
    !m->loading && !m->status && rows.first<(size_t)count && !strcmp(m->rows[rows.first].title,title);
}

static int bench_mail_accounts(App *app) { return bench_mail_row(app,MAIL_ACCOUNTS,1,"Survey mail"); }
static int bench_mail_folders(App *app) { return bench_mail_row(app,MAIL_FOLDERS,2,"Survey inbox"); }
static int bench_mail_inbox(App *app)
{
  const Pane *p=app->pane;
  const RFMailView *m=&p->mail;
  RFRange rows=bench_visible_rows(app);
  if (p->module!=RF_MESS || p->workspace!=MAIL_LIST || m->loading || m->status ||
      m->count!=BENCH_MAIL || rows.first>=(size_t)m->count) return 0;
  const RFMailRow *r=&m->rows[rows.first];
  return !strcmp(r->subtitle,"Survey crew") && r->unread && (rows.first ?
    !strncmp(r->title,"Synthetic mail ",15) : !strcmp(r->title,BENCH_SUBJECT));
}

static int bench_mail_reader(App *app)
{
  const Pane *p=app->pane;
  const RFMailView *m=&p->mail;
  const RFMailDocument *d=&m->document;
  return p->module==RF_MESS && p->workspace==MAIL_READ && m->cached_only && !m->status &&
    !strcmp(m->query.key,"bench-envelope-001") && d->state==RF_DOC_READY && d->text &&
    !strncmp(d->text,BENCH_SUBJECT "\n",sizeof(BENCH_SUBJECT)) &&
    bench_document_content(app,d->doc,BENCH_MAIL_HEAD,BENCH_MAIL_TAIL);
}
