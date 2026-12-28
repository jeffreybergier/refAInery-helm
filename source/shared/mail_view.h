#ifndef RF_MAIL_VIEW_H
#define RF_MAIL_VIEW_H
#include "mail_document.h"
/* Each Mail depth owns its local projection and scrolling state. */
static const struct { const char *title, *subtitle; } workspaces[] = {
  { .title="Chats", .subtitle="LINE, iMessage and SMS" },
  { .title="Mail", .subtitle="Accounts and mailboxes" }
};

/* Never infer roles from display names (e.g. Archive - 2026). */
static const struct { const char *role; RFIcon icon; } mailbox_roles[] = {
  {"inbox", RF_ICON_INBOX}, {"drafts", RF_ICON_DRAFTS}, {"sent", RF_ICON_SENT},
  {"archive", RF_ICON_ARCHIVE}, {"junk", RF_ICON_JUNK}, {"trash", RF_ICON_TRASH},
  {NULL, RF_ICON_FOLDER}
};

static const char *workspace_title(RFWorkspace w)
{
  switch (w) {
    case CHAT_LIST: return "Chats";
    case MAIL_ACCOUNTS: return "Mail";
    case MAIL_FOLDERS: return "Mailboxes";
    case MAIL_READ: return "Message";
    case MAIL_LIST: return "Mail";
    default: return "MESS";
  }
}

static void workspace_draw(App *app, const Pane *p, int row, int x, int y, int width, RFState state)
{
  const RFMailView *m = &p->mail;
  if (row < 0 || row >= p->count) return;
  if (p->workspace==MAIL_READ) {
    if (m->status) rf_label(&app->ui,m->status,x+20,y+2,width-40,1,RF_BODY_MUTED);
    else mail_document_draw(app,&m->document,row,x,y,width);
    return;
  }
  const Pane *child=cell_destination(app,p);
  RFCell cell={.style=RF_CELL_STANDARD,.image=CELL_SYMBOL,.accessory=CELL_DISCLOSE};
  if (p->workspace==MESS_MENU) {
    if ((size_t)row>=SDL_arraysize(workspaces)) return;
    cell.style=RF_CELL_SUBTITLE;
    cell.icon=row ? RF_ICON_CLOSED_MAIL : RF_ICON_CHAT;
    cell.title=workspaces[row].title;
    cell.subtitle=workspaces[row].subtitle;
    cell.emphasized=1;
    cell.selected=child && child->workspace==(row ? MAIL_ACCOUNTS : CHAT_LIST);
  } else if (m->status || row>=m->count) {
    int older=!m->status && m->next[0] && row==m->count;
    cell.icon=older ? RF_ICON_DOWN : RF_ICON_SYNC;
    cell.title=m->status ? m->status : older ? "Older messages" : "Refresh";
    cell.accessory=CELL_PLAIN;
    cell.disabled=m->loading;
  } else {
    const RFMailRow *item=&m->rows[row];
    const RFMailQuery *next=child ? &child->mail.query : NULL;
    cell.title=item->title;
    if (p->workspace==MAIL_FOLDERS) {
      cell.icon=mailbox_roles[item->folder_rank].icon;
      cell.emphasized=cell.icon!=RF_ICON_FOLDER;
      cell.muted_icon=!cell.emphasized;
      cell.divider=!cell.emphasized && row && m->rows[row-1].folder_rank!=item->folder_rank;
      cell.selected=next && !strcmp(next->folder,item->id);
    } else if (p->workspace==MAIL_LIST) {
      cell.style=RF_CELL_SUMMARY;
      cell.image=CELL_INITIALS;
      cell.name=cell.subtitle=item->subtitle;
      cell.value=item->date;
      cell.unread=item->unread;
      cell.accessory=CELL_PLAIN;
      cell.selected=next && !strcmp(next->key,item->id);
    } else {
      cell.style=RF_CELL_SUBTITLE;
      cell.icon=RF_ICON_CLOSED_MAIL;
      cell.subtitle=item->subtitle;
      cell.emphasized=1;
      cell.selected=next && !strcmp(next->account,item->id);
    }
  }
  rf_cell_draw(&app->ui,(SDL_Rect){x,y,width,RF_CELL_HEIGHT},cell,state);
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
  m->cached_only=m->follow_cache=0;
  if (kind==MAIL_READ) mail_document_clear(&m->document);
  rf_list_reset(&p->lv);
  m->count = 0;
  m->next[0] = 0;
  p->count = 1;
  m->status = "Mail unavailable";
#ifdef RF_NOC_CLIENT
  if (app->networked) {
    m->query.link_read=app->navigation.pending;
    int cached=!m->query.link_read && mail_project(app,p,0);
    if (cached && kind!=MAIL_READ) { app->dirty=1; return; }
    m->loading = rf_noc_worker_mail(app->noc,&m->query);
    if (m->loading) app->mail_pending=p;
    m->cached_only=cached && !m->loading;
    if (!cached) m->status = m->loading ? "Loading mail…" : kind==MAIL_READ ? "Busy — reopen message" : "Busy — tap to retry";
  }
#endif
  app->dirty = 1;
}

#ifdef RF_NOC_CLIENT
/* Include the optional continuation and the final Refresh row. */
static void mail_list_size(Pane *p)
{
  RFMailView *m=&p->mail;
  if (!m->status && !m->count && !m->next[0]) m->status="Empty — refresh";
  p->count=m->status ? 1 : m->count+!!m->next[0]+1;
}

static int mailbox_compare(const void *left,const void *right)
{
  const RFMailRow *a=left, *b=right;
  if (a->folder_rank!=b->folder_rank) return a->folder_rank-b->folder_rank;
  return a->source_index-b->source_index;
}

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
  // @relation(RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_start, role=Implementation)
  if (m->query.kind == MAIL_READ) {
    if (rc==SQLITE_ROW) {
      m->follow_cache=!legacy;
      if (m->query.thread) {
        m->members=sqlite3_column_int(s,4);
        snprintf(p->title,sizeof p->title,"%s %d of %d",m->cached_only ? "Cached" : "Thread",
                 m->query.thread,m->members);
      }
      mail_document_open(p,app->width,(const char *)sqlite3_column_text(s,0),
        (const char *)sqlite3_column_text(s,2),(const char *)sqlite3_column_text(s,1),
        legacy ? RF_DOC_STALE : (RFDocState)sqlite3_column_int(s,3));
      if (m->query.thread && !m->status) {
        RFMailDocument *d=&m->document;
        sqlite3_snprintf(sizeof d->member_folder,d->member_folder,"%s",sqlite3_column_text(s,5));
        sqlite3_snprintf(sizeof d->member_key,d->member_key,"%s",sqlite3_column_text(s,6));
      }
    } else m->status="Message unavailable";
  // @relation(RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_end)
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
      r->local=p->workspace==MAIL_ACCOUNTS && !strcmp(sub,"local");
      if (p->workspace==MAIL_ACCOUNTS) sub=r->local ? "Mailboxes" : "Read only";
      if (p->workspace==MAIL_FOLDERS) {
        int rank=0;
        while (mailbox_roles[rank].role && strcmp(mailbox_roles[rank].role,sub)) ++rank;
        r->folder_rank=rank;
        r->source_index=m->count-1;
      }
      r->unread=p->workspace==MAIL_LIST && !strncmp(sub,"Unread  ",8);
      if (r->unread) sub+=8;
      /* The cache encodes a date of at most ten bytes, two spaces, then sender. */
      r->date[0]=0;
      const char *sep=p->workspace==MAIL_LIST ? strstr(sub,"  ") : NULL;
      if (sep && (size_t)(sep-sub)<sizeof r->date) {
        memcpy(r->date,sub,(size_t)(sep-sub));
        r->date[sep-sub]=0;
        sub=sep+2;
      }
      sqlite3_snprintf(sizeof r->subtitle,r->subtitle,"%!.128s",sub);
    }
    if (p->workspace==MAIL_FOLDERS && m->count>1)
      qsort(m->rows,(size_t)m->count,sizeof *m->rows,mailbox_compare);
    m->status = !ok || rc != SQLITE_DONE ? "Mail unavailable — retry" : NULL;
    mail_list_size(p);
  }
  sqlite3_finalize(s);
  app->dirty = 1;
  return 1;
}

static void mail_unavailable(Pane *p)
{
  mail_document_clear(&p->mail.document);
  rf_list_reset(&p->lv);
  p->count=1;
  p->mail.members=0;
  p->mail.status=p->mail.query.thread ? "Thread unavailable" : "Message unavailable";
}

static void mail_complete(App *app,int legacy)
{
  Pane *p=app->mail_pending;
  app->mail_pending=NULL;
  if (!p || !p->mail.loading) return;
  RFMailView *m=&p->mail;
  m->loading=0;
  m->cached_only=!strcmp(app->outcome_buf,"MAIL FAILED");
  if (m->query.link_read) {
    /* A denied or missing target must not fall back to a stale body. */
    m->query.link_read=0;
    if (!strcmp(app->outcome_buf,"MAIL CACHED") && mail_project(app,p,0)) return;
    if (legacy && m->query.kind!=MAIL_READ && mail_project(app,p,1)) return;
  } else if (mail_project(app,p,0) || (legacy && mail_project(app,p,1))) return;
  if (m->query.kind==MAIL_READ) {
    m->follow_cache=0;
    mail_unavailable(p);
  } else m->status="Mail unavailable — retry";
  app->dirty=1;
}

static void mail_update_pane(App *app,Pane *p,unsigned revision)
{
  RFMailView *m=&p->mail;
  if (revision==m->revision || p->workspace<MAIL_ACCOUNTS || p->workspace>=MAIL_READ ||
      m->loading || p->pressed!=ELEM_NONE) return;
  m->revision=revision;
  if (!mail_project(app,p,0) && m->query.key[0]=='@') {
    /* A replaced page falls back to the first page. Keep the old key if
     * neither is ready; only the leading '@' changes during the probe. */
    m->query.key[0]=0;
    if (mail_project(app,p,0)) rf_list_reset(&p->lv);
    else m->query.key[0]='@';
  }
}

static void mail_updates(App *app)
{
  unsigned revision=rf_noc_mail_revision(app->noc);
  for (int i=WORKSPACE_DEPTH;i<=app->leaf;++i) mail_update_pane(app,&app->panes[i],revision);
  if (app->leaf==READER_DEPTH) {
    RFMailView *reader=&app->panes[READER_DEPTH].mail;
    RFMailView *list=&app->panes[READER_DEPTH-1].mail;
    if (reader->revision==list->revision || reader->loading || reader->draft || reader->pending) return;
    reader->revision=list->revision;
    /* Follow replacements only after this exact selection was admitted.
     * Never resurrect a denied external navigation from a later list poll. */
    Pane *p=&app->panes[READER_DEPTH];
    if (reader->follow_cache && !mail_project(app,p,0)) {
      mail_unavailable(p);
      app->dirty=1;
    }
    for (int i=0;i<list->count;++i) if (!strcmp(list->rows[i].id,reader->query.key)) {
      if (reader->unread!=list->rows[i].unread) app->panes[READER_DEPTH].pressed=ELEM_NONE;
      reader->unread=list->rows[i].unread;
      break;
    }
  }
}
#endif
#endif
