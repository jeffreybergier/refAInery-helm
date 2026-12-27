#ifndef RF_MAIL_VIEW_H
#define RF_MAIL_VIEW_H
/* The list pane is reused at each depth. Only an explicit selection enters
 * Chats; a chat revision must never replace an open mailbox or its menu. */
static const RFMailRow workspaces[] = {
  { "", "Chats", "LINE, iMessage and SMS" },
  { "", "Mail", "Accounts and mailboxes" }
};

static const char *workspace_title(RFWorkspace w)
{
  switch (w) {
    case CHAT_LIST: return "Chats";
    case MAIL_ACCOUNTS: return "Mail";
    case MAIL_FOLDERS: return "Mailboxes";
    case MAIL_LIST: return "Mail";
    default: return "MESS";
  }
}

static void workspace_draw(App *app, int row, int x, int y, int width)
{
  const Pane *p = &app->panes[LIST];
  const RFMailView *m = &app->mail;
  const char *title = NULL, *sub = "";
  if (row < 0 || row >= p->count) return;
  if (p->workspace == MESS_MENU) {
    if ((size_t)row >= SDL_arraysize(workspaces)) return;
    title = workspaces[row].title; sub = workspaces[row].subtitle;
  } else if (m->status) title = m->status;
  else if (row < m->count) { title = m->rows[row].title; sub = m->rows[row].subtitle; }
  else title = m->next[0] && row == m->count ? "Older messages" : "Refresh";
  if (!title) return;
  rf_label(&app->ui,title,x+20,y+7,width-56,1,RF_ROW_TITLE);
  rf_label(&app->ui,sub,x+20,y+31,width-44,1,RF_BODY_MUTED);
  if (!m->loading || p->workspace == MESS_MENU)
    rf_label(&app->ui,">",x+width-30,y+17,24,1,RF_ACCENT);
}

#ifdef RF_NOC_CLIENT
static int mail_project(App *app,int legacy);
#endif

static void mail_request(App *app, RFWorkspace kind, const char *key)
{
  Pane *p = &app->panes[LIST];
  RFMailView *m = &app->mail;
  m->query.kind = kind;
  snprintf(m->query.key,sizeof m->query.key,"%s",key);
  m->loading = 0;
  if (kind != MAIL_READ) {
    snprintf(m->page,sizeof m->page,"%s",m->query.key);
    p->workspace = kind;
    rf_list_reset(&p->lv);
    m->count = 0;
    m->next[0] = 0;
    p->count = 1;
  }
  m->status = "Mail unavailable";
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    if (mail_project(app,0)) { app->dirty=1; return; }
    m->loading = rf_noc_worker_mail(app->noc,&m->query);
    m->status = m->loading ? "Loading mail…" : "Busy — tap to retry";
  }
#endif
  if (kind == MAIL_READ) {
    m->status = NULL;
    if (!m->loading) p->reader.text = sqlite3_mprintf("Busy — close and try again");
  }
  app->dirty = 1;
}

#ifdef RF_NOC_CLIENT
static int mail_project(App *app,int legacy)
{
  Pane *p = &app->panes[LIST];
  RFMailView *m = &app->mail;
  sqlite3_stmt *s = NULL;
  if (legacy) sqlite3_prepare_v2(app->store.db,"SELECT id,title,subtitle FROM helm_mail_page ORDER BY rowid",-1,&s,NULL);
  else s=rf_mail_cached(&app->store,&m->query);
  int rc=s ? sqlite3_step(s) : SQLITE_ERROR;
  if (rc!=SQLITE_ROW && !(legacy && rc==SQLITE_DONE)) { sqlite3_finalize(s); return 0; }
  int ok=1;
  p->pressed=ELEM_NONE;
  if (m->query.kind == MAIL_READ) {
    if (rc==SQLITE_ROW)
      p->reader.text = sqlite3_mprintf("%s",sqlite3_column_text(s,1));
    m->status = NULL;
    if (!p->reader.text) p->reader.text = sqlite3_mprintf("Message unavailable");
  } else {
    m->count=0;
    m->next[0]=0;
    for (;ok && rc==SQLITE_ROW;rc=sqlite3_step(s)) {
      const char *id = (const char *)sqlite3_column_text(s,0);
      const char *title = (const char *)sqlite3_column_text(s,1);
      if (!id) { ok = 0; break; }
      if (!title) { snprintf(m->next,sizeof m->next,"%s",id); continue; }
      if (m->count == 4096) { ok = 0; break; }
      if (m->count == m->capacity) {
        int cap = m->capacity ? 2*m->capacity : 32;
        RFMailRow *rows = realloc(m->rows,(size_t)cap*sizeof *rows);
        if (!rows) { ok = 0; break; }
        m->capacity = cap; m->rows = rows;
      }
      RFMailRow *r = &m->rows[m->count++];
      snprintf(r->id,sizeof r->id,"%s",id);
      sqlite3_snprintf(sizeof r->title,r->title,"%!.128s",title);
      sqlite3_snprintf(sizeof r->subtitle,r->subtitle,"%!.128s",sqlite3_column_text(s,2));
    }
    m->status = !ok || rc != SQLITE_DONE ? "Mail unavailable — retry" :
      (m->count || m->next[0]) ? NULL : "Empty — refresh";
    p->count = m->status ? 1 : m->count + !!m->next[0] + 1;
  }
  sqlite3_finalize(s);
  app->dirty = 1;
  return 1;
}

static void mail_complete(App *app,int legacy)
{
  Pane *p=&app->panes[LIST];
  RFMailView *m=&app->mail;
  if (!m->loading || app->leaf!=LIST || p->workspace<MAIL_ACCOUNTS) return;
  m->loading=0;
  if (mail_project(app,0) || (legacy && mail_project(app,1))) return;
  if (m->query.kind==MAIL_READ) p->reader.text=sqlite3_mprintf("Message unavailable");
  else m->status="Mail unavailable — retry";
  app->dirty=1;
}

static void mail_updates(App *app)
{
  Pane *p=&app->panes[LIST];
  RFMailView *m=&app->mail;
  unsigned revision=rf_noc_mail_revision(app->noc);
  if (revision==m->revision || app->leaf!=LIST || p->module!=RF_MESS || p->workspace<MAIL_ACCOUNTS ||
      m->loading || p->reader.text || p->pressed!=ELEM_NONE) return;
  m->revision=revision;
  m->query.kind=p->workspace;
  snprintf(m->query.key,sizeof m->query.key,"%s",m->page);
  if (!mail_project(app,0) && m->page[0]=='@') {
    /* The current page may have been replaced during reconciliation. */
    m->query.key[0]=0;
    if (mail_project(app,0)) { m->page[0]=0; rf_list_reset(&p->lv); }
  }
}
#endif
#endif
