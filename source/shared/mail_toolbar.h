/* Shared controls use exactly the same rectangles for painting and hit testing. */
static int mail_destination(const App *app,const char *role)
{
  const RFMailQuery *q=&app->pane->mail.query;
  int depth=depth_of(app,app->pane);
  if (depth<2) return 0;
  const Pane *parent=&app->panes[depth-2];
  const RFMailView *folders=&parent->mail;
  if (parent->workspace==MESS_MENU) {
    for (int i=0;i<folders->count;i++) {
      const RFInbox *box=&folders->inboxes[i];
      if (inbox_matches(box,q)) return box->local && (!strcmp(role,"archive") ? box->archive :
                                                     !strcmp(role,"trash") && box->trash);
    }
    return 0;
  }
  if (parent->workspace!=MAIL_FOLDERS || strcmp(folders->query.account,q->account)) return 0;
  int matches=0;
  if (folders->status) return 0;
  for (int i=0;i<folders->count;++i) {
    const RFMailRow *r=&folders->rows[i];
    const char *found=mailbox_roles[r->folder_rank].role;
    if (!found || strcmp(found,role)) continue;
    if (!strcmp(r->id,q->folder)) return 0;
    ++matches;
  }
  return matches==1;
}

static void mail_controls(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  RFMailView *m=&p->mail;
  if (!app->networked || (m->status && !m->query.thread)) return;
  int busy=m->loading || m->pending!=MAIL_IDLE;
  SDL_Rect row=toolbar_box(app);
  if (!m->draft) {
    int member=m->query.thread;
    SDL_Rect thread=rf_bar_row(app->width,footer_top(app));
    rf_control(pass,(RFControl){.id=ELEM_MAIL_THREAD,.title=member ? "Message" :
      m->local ? "Thread" : "Thread unavailable · Read only",
      .frame=member ? rf_bar_slot(thread,0,3) : thread,.disabled=busy || !m->local});
    if (member) {
      rf_control(pass,(RFControl){.id=ELEM_MAIL_PREV,.title="Previous",.frame=rf_bar_slot(thread,1,3),
        .disabled=m->loading || member<=1});
      rf_control(pass,(RFControl){.id=ELEM_MAIL_NEXT,.title="Next",.frame=rf_bar_slot(thread,2,3),
        .disabled=m->loading || member>=m->members});
      return;
    }
  }
  if (!mail_writable(app,p)) return;
  if (m->token[0]) return; /* Review controls belong to the modal reader. */
  if (m->draft) {
    const char *tabs[]={"To","Subject","Body","Cancel"};
    for (int i=0;i<4;++i) rf_control(pass,(RFControl){.id=i==3 ? ELEM_MAIL_CANCEL : ELEM_MAIL_FIELD+i,
      .style=i==3 ? RF_COMPACT : RF_TAB,.size=12,.selected=i==m->field,.title=tabs[i],.frame=chip_box(app,i),.disabled=busy});
    if (pass->paint && recipient_height(app)) {
      char recipient[256];
      sqlite3_snprintf(sizeof recipient,recipient,"%sTo: %!.48s",m->draft->quote[0] ? "Includes quote · " : "",
                       m->draft->fields[MAIL_TO]);
      rf_label(&app->ui,recipient,row.x+pass->dx,footer_top(app)+4,row.w,1,RF_CAPTION);
    }
    const char *title=m->field==MAIL_TO ? "Emails, comma-separated" : m->field==MAIL_SUBJECT ? "Subject" :
      m->draft->forward ? "Write message" : "Write reply";
    if (p->draft[0]) title=p->draft;
#ifdef RF_PLATFORM_EDITOR
    if (p->writing) title="";
#endif
    rf_control(pass,(RFControl){.id=ELEM_COMPOSER,.frame=composer_box(app),.style=RF_FIELD,
      .title=title,.placeholder=!p->draft[0],.disabled=busy});
    const char *body=m->draft->fields[MAIL_BODY];
    rf_control(pass,(RFControl){.id=ELEM_MAIL_REVIEW,.title="Review",.frame=queue_box(app),
      .disabled=busy || p->composing || !*m->draft->fields[MAIL_TO] || !body[strspn(body," \r\n\t")]});
    return;
  }
  const char *titles[]={"Delete","Archive","Reply","Forward",m->unread ? "Read" : "Unread"};
  const RFIcon icons[]={RF_ICON_TRASH,RF_ICON_ARCHIVE,RF_ICON_REPLY,RF_ICON_FORWARD,
    m->unread ? RF_ICON_OPEN_MAIL : RF_ICON_CLOSED_MAIL};
  row.h=RF_BAR_CAPTION_STEP-RF_BAR_PAD;
  row.y=app->height-RF_BAR_CAPTION_STEP;
  for (int i=0;i<5;++i) {
    int disabled=busy || (i==0 && !mail_destination(app,"trash")) || (i==1 && !mail_destination(app,"archive"));
    rf_control(pass,(RFControl){.id=ELEM_MAIL_DELETE+i,.frame=rf_bar_slot(row,i,5),.style=RF_ICON_LABEL,
      .title=titles[i],.icon=icons[i],.disabled=disabled});
  }
}
