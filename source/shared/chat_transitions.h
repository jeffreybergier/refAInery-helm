/* Reconcile by stable identity even when a poll reorders the bounded window.
 * Return the number of newly queued sends at the end of the conversation. */
static int chat_sends(App *app,int live,Uint32 now)
{
  Pane *p=app->pane;
  ChatMotion *m=&p->motion;
  ChatSend old[OUTBOX_MAX];
  int n=m->n;
  memcpy(old,m->sends,sizeof old);
  memset(m->sends,0,sizeof m->sends);
  m->n=(int)p->pending_n;
  int added=0;
  for (int i=0;i<m->n;i++) {
    const RFSend *s=p->win_pending+i;
    ChatSend *d=m->sends+i;
    for (int j=0;j<n;j++) if (!strcmp(old[j].operation,s->operation)) {
      *d=old[j]; old[j].operation[0]=0;
      break;
    }
    if (!d->operation[0]) {
      strcpy(d->operation,s->operation);
      chat_delivery(&d->delivery,s->status,now,0);
      if (added==i) added++;
    } else if (d->delivery.state!=s->status) chat_delivery(&d->delivery,s->status,now,live);
  }
  /* A fast ACK can replace a queued row before we ever see ACCEPTED. */
  if (live && p->module==RF_MESS) for (int i=0;i<n;i++) {
    ChatSend *d=old+i;
    ChatEcho *echo=m->echoes+m->next_echo;
    if (!d->operation[0] || !rf_store_mess_echo(&app->store,p->thread,d->operation,echo->id)) continue;
    echo->delivery=d->delivery;
    if (echo->delivery.state!=RF_ACCEPTED) chat_delivery(&echo->delivery,RF_ACCEPTED,now,1);
    m->next_echo=(m->next_echo+1)%OUTBOX_MAX;
  }
  return added;
}

/* Only a send accompanying dismissal follows the moving bottom edge.
 * Incoming bubbles and horizontal delivery feedback keep their own clocks. */
static double keyboard_send_phase(const App *app,const Pane *p)
{
  const RFKeyboardMotion *k=&app->keyboard;
  return k->owner==p && !k->to ? k->phase : 1.;
}

/* Sample once per committed refresh, not on each paint or history page. */
static void chat_motion_prepare(App *app)
{
  Pane *p=app->pane;
  ChatMotion *m=&p->motion;
  if (p->screen!=DETAIL || !(p->module==RF_MESS || floor_chat(p))) return;
  if (!m->changed) {
    /* A refresh while reading history did not load the head. Establish
     * it without motion on returning to the tail. */
    if (m->ready && !m->newest[0] && !p->win_first && p->win_n) strcpy(m->newest,p->win_entries[0].id);
    return;
  }
  m->changed=0;
  int live=m->ready && app->animate_feedback && !app->slide && !app->background;
  int follow=live && m->follow && !p->newest && !p->down && !p->lv.fling && !pane_layer(p);
  Uint32 now=app->motion_sampled;
  /* Start at the first presented frame, not the last sample before idle. */
  if (m->removed_height && !m->closing) {
    m->deleted=now;
    m->closing=m->removed_height;
  }
  int queued=chat_sends(app,live,now);
  long first=p->count+m->n-queued;
  /* History grows at the other end. Only entries newer than the previous
   * head qualify; an edited head and a reconciled echo are not insertions. */
  int tail=!p->win_first && (!p->count || p->win_n);
  if (follow && tail && p->count>m->count) {
    int added=0;
    while (added<p->win_n && strcmp(p->win_entries[added].id,m->newest)) added++;
    if (added<p->win_n || !m->count || p->count-m->count>=p->win_n) {
      for (int i=0;i<added;i++) {
        int echo=0;
        for (int j=0;j<OUTBOX_MAX;j++)
          if (!strcmp(p->win_entries[i].id,m->echoes[j].id)) echo=1;
        if (!echo) first=SDL_min(first,p->count-1-i);
      }
    }
  }
  m->count=p->count;
  strcpy(m->newest,tail && p->win_n ? p->win_entries[0].id : "");
  m->ready=1;
  if (follow && tail && first<p->count+m->n) {
    int area=area_height(app);
    int top=rf_list_y(&p->lv,first,CHAT_ESTIMATE);
    int end=rf_list_y(&p->lv,p->count+m->n,CHAT_ESTIMATE);
    /* A session can retain accepted outbox rows below an agent response.
     * Don't replay those heights as part of the new insertion. */
    int inserted=first<p->count ? rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-top : 0;
    inserted+=end-rf_list_y(&p->lv,p->count+m->n-queued,CHAT_ESTIMATE);
    m->first=first;
    m->push=SDL_min(area,SDL_min(SDL_max(0,end-area),inserted)+m->shift);
    m->space=SDL_max(0,area-top);
    m->entered=now;
    m->with_keyboard=queued && keyboard_send_phase(app,p)<1.;
    m->entering=1;
  }
  chat_motion_tick(m,now,keyboard_send_phase(app,p));
}

#ifdef RF_NOC_CLIENT
/* The local deletion commits immediately. Retain only the outgoing visual
 * for the collapse, not an actionable row or a second durable operation. */
static void chat_removed(App *app,const char *operation)
{
  Pane *p=app->pane;
  ChatMotion *m=&p->motion;
  if (!app->animate_feedback) return;
  for (int i=0;i<(int)p->pending_n;i++) {
    const RFSend *s=p->win_pending+i;
    if (strcmp(s->operation,operation)) continue;
    long row=p->count+(long)p->pending_n-1-i;
    int slot=(int)(row-p->lv.first);
    if (slot<0 || slot>=p->lv.measured) return;
    m->removed=*s;
    m->removed_row=row;
    m->removed_height=p->lv.offset[slot+1]-p->lv.offset[slot];
    m->removed_width=p->lv.bubble[slot];
    m->removed_date=p->lv.date[slot];
    m->closing=m->entering=m->shift=m->gap=0;
    return;
  }
}
#endif
