#ifndef RF_MESS_MENU_H
#define RF_MESS_MENU_H

/* Messages is a collection, never a routing provider. The menu has three
 * fixed chat rows, one shortcut per resolved inbox and a final browser. */
static const struct { const char *title, *scope; RFIcon icon; RFDestination route; } chat_destinations[]={
  {"All Chats","",RF_ICON_LIST,LINK_CHATS},
  {"LINE","line",RF_ICON_LINE,LINK_LINE},
  {"Messages","messages",RF_ICON_CHAT,LINK_MESSAGES}
};
enum { CHAT_DESTINATIONS=SDL_arraysize(chat_destinations) };

static int chat_destination(const Pane *p)
{
  for (int i=1;i<CHAT_DESTINATIONS;i++)
    if (!strcmp(p->service,chat_destinations[i].scope)) return i;
  return 0;
}

static int inbox_matches(const RFInbox *box,const RFMailQuery *q)
{ return !strcmp(box->account,q->account) && !strcmp(box->folder,q->folder); }

#ifdef RF_NOC_CLIENT
/* Replace a complete projection only. A failed mail read must never block
 * the chat menu, erase a committed shortcut or retarget a pressed row. */
static void mess_inboxes(App *app,Pane *p,unsigned revision)
{
  if (p->pressed!=ELEM_NONE) return;
  RFMailView *m=&p->mail;
  m->revision=revision;
  sqlite3_stmt *s=rf_mail_cached(&app->store,&(RFMailQuery){.kind=MESS_MENU});
  if (!s) return;
  RFInbox *boxes=NULL;
  int count=0,capacity=0,rc;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    if (count>=4096) break;
    if (count==capacity) {
      capacity=capacity ? 2*capacity : 4;
      RFInbox *next=realloc(boxes,(size_t)capacity*sizeof *boxes);
      if (!next) break;
      boxes=next;
    }
    RFInbox *box=&boxes[count++];
    sqlite3_snprintf(sizeof box->account,box->account,"%s",sqlite3_column_text(s,0));
    sqlite3_snprintf(sizeof box->folder,box->folder,"%s",sqlite3_column_text(s,1));
    sqlite3_snprintf(sizeof box->title,box->title,"%!.120s Inbox",sqlite3_column_text(s,6));
    box->unread=sqlite3_column_int(s,2);
    box->archive=sqlite3_column_int(s,3);
    box->trash=sqlite3_column_int(s,4);
    box->local=sqlite3_column_int(s,5);
  }
  sqlite3_finalize(s);
  if (rc!=SQLITE_DONE) { free(boxes); return; }
  free(m->inboxes);
  m->inboxes=boxes;
  m->count=count;
  p->count=CHAT_DESTINATIONS+count+1;
  app->dirty=1;
}
#endif

static void mess_menu_open(App *app,Pane *p)
{
  p->count=CHAT_DESTINATIONS+1;
  rf_store_chat_counts(&app->store,&p->mail.chats);
#ifdef RF_NOC_CLIENT
  if (app->networked) mess_inboxes(app,p,rf_noc_mail_revision(app->noc));
#endif
}

static int mess_menu_cell(const RFMailView *m,int row,const Pane *child,RFCell *cell)
{
  cell->emphasized=1;
  if (row<CHAT_DESTINATIONS) {
    cell->title=chat_destinations[row].title;
    cell->icon=chat_destinations[row].icon;
    cell->selected=child && child->workspace==CHAT_LIST && chat_destination(child)==row;
    return row==0 ? m->chats.all : row==1 ? m->chats.line : m->chats.messages;
  }
  int i=row-CHAT_DESTINATIONS;
  if (i<m->count) {
    const RFInbox *box=&m->inboxes[i];
    cell->title=box->title;
    cell->icon=RF_ICON_INBOX;
    cell->divider=!i;
    if (!box->local) { cell->style=RF_CELL_SUBTITLE; cell->subtitle="Read only"; }
    cell->selected=child && child->workspace==MAIL_LIST && inbox_matches(box,&child->mail.query);
    return box->unread;
  }
  cell->title="Mailboxes";
  cell->icon=RF_ICON_FOLDER;
  cell->divider=1;
  cell->selected=child && child->workspace==MAIL_ACCOUNTS;
  return 0;
}
#endif
