#ifndef RF_MAIL_VIEW_H
#define RF_MAIL_VIEW_H
/* Each Mail depth owns its local projection and scrolling state. */
static const RFMailRow workspaces[] = {
  { "", "Chats", "LINE, iMessage and SMS", 0 },
  { "", "Mail", "Accounts and mailboxes", 0 }
};

static const char *workspace_title(RFWorkspace w)
{
  switch (w) {
    case CHAT_LIST: return "Chats";
    case MAIL_ACCOUNTS: return "Mail";
    case MAIL_FOLDERS: return "Mailboxes";
    case MAIL_READ: case MAIL_LIST: return "Mail";
    default: return "MESS";
  }
}

static void workspace_draw(App *app, const Pane *p, int row, int x, int y, int width, RFState state)
{
  const RFMailView *m = &p->mail;
  const char *title = NULL, *sub = "";
  if (row < 0 || row >= p->count) return;
  if (p->workspace == MESS_MENU) {
    if ((size_t)row >= SDL_arraysize(workspaces)) return;
    title = workspaces[row].title; sub = workspaces[row].subtitle;
  } else if (m->status) title = m->status;
  else if (row < m->count) {
    const RFMailRow *item = &m->rows[row];
    title = item->title; sub = item->subtitle;
    if (p->workspace == MAIL_LIST) {
      const char *sender = strstr(sub,"  ");
      sender = sender && sender[2] ? sender+2 : title;
      identity(app,(SDL_Rect){14+x,y,width-28,60},state,sender,0,item->unread);
      rf_label(&app->ui,title,66+x,y+7,width-82,1,item->unread ? RF_ROW_TITLE : RF_BODY);
      rf_label(&app->ui,sub,66+x,y+31,width-82,1,item->unread ? RF_NOTE : RF_NOTE_MUTED);
      return;
    }
  }
  else title = m->next[0] && row == m->count ? "Older messages" : "Refresh";
  if (!title) return;
  rf_label(&app->ui,title,x+20,y+7,width-56,1,RF_ROW_TITLE);
  rf_label(&app->ui,sub,x+20,y+31,width-44,1,RF_BODY_MUTED);
  if (!m->loading || p->workspace == MESS_MENU)
    rf_label(&app->ui,">",x+width-30,y+17,24,1,RF_ACCENT);
}

#ifdef RF_NOC_CLIENT
static int mail_project(App *app,Pane *p,int legacy);
#endif

static void mail_request(App *app, RFWorkspace kind, const char *key)
{
  Pane *p = app->pane;
  RFMailView *m = &p->mail;
  p->workspace = kind;
  m->query.kind = kind;
  snprintf(m->query.key,sizeof m->query.key,"%s",key);
  m->loading = 0;
  if (kind != MAIL_READ) {
    snprintf(m->page,sizeof m->page,"%s",m->query.key);
    rf_list_reset(&p->lv);
    m->count = 0;
    m->next[0] = 0;
    p->count = 1;
  }
  m->status = "Mail unavailable";
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    if (mail_project(app,p,0)) { app->dirty=1; return; }
    m->loading = rf_noc_worker_mail(app->noc,&m->query);
    if (m->loading) app->mail_pending=p;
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
static int mail_project(App *app,Pane *p,int legacy)
{
  RFMailView *m = &p->mail;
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
      /* Both the pre-existing SQLite cache and cold reads encode this fixed
       * prefix before the date. Decode once, never test the sender or subject. */
      const char *sub=(const char *)sqlite3_column_text(s,2);
      if (!sub) sub="";
      r->unread=p->workspace==MAIL_LIST && !strncmp(sub,"Unread  ",8);
      sqlite3_snprintf(sizeof r->subtitle,r->subtitle,"%!.128s",sub+(r->unread ? 8 : 0));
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
  Pane *p=app->mail_pending;
  app->mail_pending=NULL;
  if (!p || !p->mail.loading) return;
  RFMailView *m=&p->mail;
  m->loading=0;
  if (mail_project(app,p,0) || (legacy && mail_project(app,p,1))) return;
  if (m->query.kind==MAIL_READ) p->reader.text=sqlite3_mprintf("Message unavailable");
  else m->status="Mail unavailable — retry";
  app->dirty=1;
}

static void mail_update_pane(App *app,Pane *p,unsigned revision)
{
  RFMailView *m=&p->mail;
  if (revision==m->revision || p->workspace<MAIL_ACCOUNTS || p->workspace==MAIL_READ ||
      m->loading || p->pressed!=ELEM_NONE) return;
  m->revision=revision;
  m->query.kind=p->workspace;
  snprintf(m->query.key,sizeof m->query.key,"%s",m->page);
  if (!mail_project(app,p,0) && m->page[0]=='@') {
    /* The current page may have been replaced during reconciliation. */
    m->query.key[0]=0;
    if (mail_project(app,p,0)) { m->page[0]=0; rf_list_reset(&p->lv); }
  }
}

static void mail_updates(App *app)
{
  unsigned revision=rf_noc_mail_revision(app->noc);
  for (int i=WORKSPACE_DEPTH;i<=app->leaf;++i) mail_update_pane(app,&app->panes[i],revision);
}
#endif
#endif
