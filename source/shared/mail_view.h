#ifndef RF_MAIL_VIEW_H
#define RF_MAIL_VIEW_H
#include "mail_document.h"
#include "mess_menu.h"

/* Never infer roles from display names (e.g. Archive - 2026). */
static const struct { const char *role; RFIcon icon; } mailbox_roles[] = {
  {"inbox", RF_ICON_INBOX}, {"drafts", RF_ICON_DRAFTS}, {"sent", RF_ICON_SENT},
  {"archive", RF_ICON_ARCHIVE}, {"junk", RF_ICON_JUNK}, {"trash", RF_ICON_TRASH},
  {NULL, RF_ICON_FOLDER}
};

static const char *workspace_title(const Pane *p)
{
  switch (p->workspace) {
    case CHAT_LIST: return chat_destinations[chat_destination(p)].title;
    case MAIL_ACCOUNTS: return "Mailboxes";
    case MAIL_FOLDERS: return *p->mail.folder_name ? p->mail.folder_name : p->mail.query.account;
    case MAIL_READ: return !p->mail.status && p->mail.document.text && *p->title ? p->title : "Message";
    case MAIL_LIST: return p->mail.folder_name;
    default: return "MESS";
  }
}

/* Both routes retain the parent projection, including acknowledgments. Never
 * estimate a folder total from the current page of envelopes. */
static int mail_list_unread(const Pane *parent,const RFMailQuery *q)
{
  const RFMailView *m=&parent->mail;
  if (parent->workspace==MESS_MENU) {
    for (int i=0;i<m->count;i++)
      if (inbox_matches(&m->inboxes[i],q)) return m->inboxes[i].unread;
  } else if (parent->workspace==MAIL_FOLDERS && !strcmp(m->query.account,q->account)) {
    for (int i=0;i<m->count;i++)
      if (!strcmp(m->rows[i].id,q->folder)) return m->rows[i].unread;
  }
  return 0;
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
  int count=0;
  if (p->workspace==MESS_MENU) {
    count=mess_menu_cell(m,row,child,&cell);
  } else if (m->status || row>=m->count) {
    if (m->status) cell.image=CELL_NONE;
    else cell.icon=RF_ICON_DOWN;
    cell.title=m->status ? m->status : "Older messages";
    cell.accessory=CELL_PLAIN;
    cell.disabled=m->status || m->loading;
  } else {
    const RFMailRow *item=&m->rows[row];
    const RFMailQuery *next=child ? &child->mail.query : NULL;
    cell.title=item->title;
    if (p->workspace==MAIL_FOLDERS) {
      cell.icon=mailbox_roles[item->folder_rank].icon;
      cell.emphasized=cell.icon!=RF_ICON_FOLDER;
      if (!cell.emphasized) cell.image=CELL_NONE;
      count=item->unread;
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
      cell.icon=RF_ICON_CLOSED_MAIL;
      if (!item->local) { cell.style=RF_CELL_SUBTITLE; cell.subtitle="Read only"; }
      cell.emphasized=1;
      cell.selected=next && !strcmp(next->account,item->id);
    }
  }
  char badge[24];
  if (count>0) { snprintf(badge,sizeof badge,"%d",count); cell.value=badge; }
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
  if (kind==MAIL_READ) { m->opening=NULL; mail_document_clear(&m->document); }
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
    if (!cached) m->status = m->loading ? "Loading mail…" : kind==MAIL_READ ? "Busy — reopen message" : "Mail busy";
  }
#endif
  app->dirty = 1;
}

#ifdef RF_NOC_CLIENT
/* Only a real continuation is actionable. Status rows are informational. */
static void mail_list_size(Pane *p)
{
  RFMailView *m=&p->mail;
  if (!m->status && !m->count && !m->next[0]) m->status="Empty";
  p->count=m->status ? 1 : m->count+!!m->next[0];
}

static int mailbox_compare(const void *left,const void *right)
{
  const RFMailRow *a=left, *b=right;
  if (a->folder_rank!=b->folder_rank) return a->folder_rank-b->folder_rank;
  return a->source_index-b->source_index;
}

static RFMailQuery mail_placement(const RFMailView *m)
{
  RFMailQuery q=m->query;
  if (q.thread) {
    strcpy(q.folder,m->document.member_folder);
    strcpy(q.key,m->document.member_key);
    q.thread=0;
  }
  return q;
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
      m->opening=NULL;
      m->follow_cache=!legacy;
      if (m->query.thread) m->members=sqlite3_column_int(s,4);
      mail_document_open(p,app->width,(const char *)sqlite3_column_text(s,0),
        (const char *)sqlite3_column_text(s,2),(const char *)sqlite3_column_text(s,1),
        legacy ? RF_DOC_STALE : (RFDocState)sqlite3_column_int(s,3));
      if (m->query.thread && !m->status) {
        RFMailDocument *d=&m->document;
        sqlite3_snprintf(sizeof d->member_folder,d->member_folder,"%s",sqlite3_column_text(s,5));
        sqlite3_snprintf(sizeof d->member_key,d->member_key,"%s",sqlite3_column_text(s,6));
      }
      if (!m->status) {
        RFMailQuery target=mail_placement(m);
        RFMailDocument *d=&m->document;
        rf_mail_parts(&app->store,&target,d);
        d->part_rows=2*d->part_count+!d->parts_known;
        d->header_rows+=d->part_rows;
        p->count+=d->part_rows;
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
      if (p->workspace==MAIL_FOLDERS) {
        int rank=0;
        while (mailbox_roles[rank].role && strcmp(mailbox_roles[rank].role,sub)) ++rank;
        r->folder_rank=rank;
        r->source_index=m->count-1;
      }
      r->unread=p->workspace==MAIL_LIST && !strncmp(sub,"Unread  ",8);
      if (r->unread) sub+=8;
      if (p->workspace==MAIL_FOLDERS && !legacy) r->unread=sqlite3_column_int(s,3);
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
    m->status = !ok || rc != SQLITE_DONE ? "Mail unavailable" : NULL;
    mail_list_size(p);
  }
  sqlite3_finalize(s);
  app->dirty = 1;
  return 1;
}

static void mail_unavailable(Pane *p)
{
  p->mail.opening=NULL;
  mail_document_clear(&p->mail.document);
  rf_list_reset(&p->lv);
  p->count=1;
  p->mail.members=0;
  p->mail.status=p->mail.query.thread ? "Thread unavailable" : "Message unavailable";
}

/* A bounded thread response can leave older members pending. Refresh only
 * the visible placement, once; never recursively re-request a pending read. */
enum { MAIL_MEMBER_LOADING=2 };
static void mail_member_refresh(App *app,Pane *p)
{
  RFMailView *m=&p->mail;
  if (!m->query.thread || m->status || m->document.parts_known || m->cached_only) return;
  RFMailQuery q=mail_placement(m);
  if (*q.folder && *q.key && rf_noc_worker_mail(app->noc,&q)) {
    m->loading=MAIL_MEMBER_LOADING;
    app->mail_pending=p;
  }
}

static void mail_complete(App *app,int legacy)
{
  Pane *p=app->mail_pending;
  app->mail_pending=NULL;
  if (!p || !p->mail.loading) return;
  RFMailView *m=&p->mail;
  int member=m->loading==MAIL_MEMBER_LOADING;
  m->loading=0;
  m->cached_only=!strcmp(app->outcome_buf,"MAIL FAILED");
  if (m->query.link_read) {
    /* A denied or missing target must not fall back to a stale body. */
    m->query.link_read=0;
    if (!strcmp(app->outcome_buf,"MAIL CACHED") && mail_project(app,p,0)) return;
    if (legacy && m->query.kind!=MAIL_READ && mail_project(app,p,1)) return;
  } else if (mail_project(app,p,0) || (legacy && mail_project(app,p,1))) {
    if (!member) mail_member_refresh(app,p);
    return;
  }
  if (m->query.kind==MAIL_READ) {
    m->follow_cache=0;
    mail_unavailable(p);
  } else m->status="Mail unavailable";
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
  Pane *menu=&app->panes[LIST];
  if (app->leaf>=LIST && menu->workspace==MESS_MENU && menu->mail.revision!=revision)
    mess_inboxes(app,menu,revision);
  for (int i=WORKSPACE_DEPTH;i<=app->leaf;++i) mail_update_pane(app,&app->panes[i],revision);
  Pane *p=&app->panes[app->leaf];
  if (p->workspace==MAIL_READ) {
    RFMailView *reader=&p->mail;
    RFMailView *list=&app->panes[app->leaf-1].mail;
    if (reader->revision==list->revision || reader->loading || reader->opening || reader->document.download ||
        reader->draft || reader->pending || pane_layer(p)) return;
    reader->revision=list->revision;
    /* Follow replacements only after this exact selection was admitted.
     * Never resurrect a denied external navigation from a later list poll. */
    if (reader->follow_cache && !mail_project(app,p,0)) {
      mail_unavailable(p);
      app->dirty=1;
    }
    for (int i=0;i<list->count;++i) if (!strcmp(list->rows[i].id,reader->query.key)) {
      if (reader->unread!=list->rows[i].unread) p->pressed=ELEM_NONE;
      reader->unread=list->rows[i].unread;
      break;
    }
  }
}
#endif
#endif
