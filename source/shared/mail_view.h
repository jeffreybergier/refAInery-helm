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

static void mail_request(App *app, RFWorkspace kind, const char *key)
{
  Pane *p = &app->panes[LIST];
  RFMailView *m = &app->mail;
  m->query.kind = kind;
  snprintf(m->query.key,sizeof m->query.key,"%s",key);
  m->loading = 0;
  if (kind != MAIL_READ) {
    p->workspace = kind;
    rf_list_reset(&p->lv);
    m->count = 0;
    m->next[0] = 0;
    p->count = 1;
  }
  m->status = "Mail unavailable";
#ifdef RF_NOC_CLIENT
  if (app->networked) {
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
static void mail_complete(App *app, int ok)
{
  Pane *p = &app->panes[LIST];
  RFMailView *m = &app->mail;
  if (!m->loading || app->leaf != LIST || p->workspace < MAIL_ACCOUNTS) return;
  m->loading = 0;
  p->pressed = ELEM_NONE;
  sqlite3_stmt *s = NULL;
  ok = ok && sqlite3_prepare_v2(app->store.db,"SELECT id,title,subtitle FROM helm_mail_page ORDER BY rowid",-1,&s,NULL) == SQLITE_OK;
  if (m->query.kind == MAIL_READ) {
    if (ok && sqlite3_step(s) == SQLITE_ROW)
      p->reader.text = sqlite3_mprintf("%s",sqlite3_column_text(s,1));
    m->status = NULL;
    if (!p->reader.text) p->reader.text = sqlite3_mprintf("Message unavailable");
  } else {
    int rc = SQLITE_ERROR;
    while (ok && (rc = sqlite3_step(s)) == SQLITE_ROW) {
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
      m->count ? NULL : "Empty — refresh";
    p->count = m->status ? 1 : m->count + !!m->next[0] + 1;
  }
  sqlite3_finalize(s);
  app->dirty = 1;
}
#endif
#endif
