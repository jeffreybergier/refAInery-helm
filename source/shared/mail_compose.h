/* One local draft per profile, source placement and operation. No review token
 * is persisted or reused when editing, navigating or restoring a draft. */
static int mail_save(App *app,Pane *p)
{
  RFMailView *m=&p->mail;
  RFMailDraft *d=m->draft;
  if (!d) return 1;
  memcpy(d->fields[m->field],p->draft,strlen(p->draft)+1);
  const RFMailQuery *q=&m->query;
  char *sql=sqlite3_mprintf("INSERT OR REPLACE INTO mail_drafts VALUES(%Q,%Q,%Q,%d,%Q,%Q,%Q)",
    q->account,q->folder,q->key,d->forward,d->fields[0],d->fields[1],d->fields[2]);
  int ok=sql && sqlite3_exec(app->store.db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  if (!ok) p->notice="Could not save draft";
  return ok;
}

static void mail_cleanup(RFMailView *m)
{
  mail_document_clear(&m->document);
  m->opening=NULL;
  destroy_texture(m->image); m->image=NULL;
  free(m->inboxes);
  free(m->draft);
}

#ifdef RF_NOC_CLIENT
static int mail_saved(App *app,RFMailDraft *d,int remove)
{
  const RFMailQuery *q=&app->pane->mail.query;
  char *sql=sqlite3_mprintf("%s FROM mail_drafts WHERE account=%Q AND folder=%Q AND message=%Q AND forward=%d",
    remove ? "DELETE" : "SELECT recipient,subject,body",q->account,q->folder,q->key,d->forward);
  sqlite3_stmt *s=NULL;
  int rc=sql ? sqlite3_prepare_v2(app->store.db,sql,-1,&s,NULL) : SQLITE_NOMEM;
  sqlite3_free(sql);
  if (rc==SQLITE_OK) rc=sqlite3_step(s);
  if (rc==SQLITE_ROW) for (int i=0;i<MAIL_FIELDS;++i) {
    const char *v=(const char *)sqlite3_column_text(s,i);
    if (!v || strlen(v)>TEXT_LIMIT) { rc=SQLITE_ERROR; break; }
    memcpy(d->fields[i],v,strlen(v)+1);
  }
  sqlite3_finalize(s);
  return rc==SQLITE_ROW ? 1 : rc==SQLITE_DONE ? 0 : -1;
}

static void mail_edit_field(App *app,int field)
{
  Pane *p=app->pane;
  stop_text(app);
  p->mail.field=field;
  const char *text=p->mail.draft->fields[field];
  memcpy(p->draft,text,strlen(text)+1);
  p->notice=NULL;
}

static void mail_end_review(App *app)
{
  app->pane->mail.token[0]=0;
  reader_close(&app->pane->reader);
}

static void mail_close_draft(App *app)
{
  Pane *p=app->pane;
  stop_text(app);
  free(p->mail.draft);
  p->mail.draft=NULL;
  p->draft[0]=0;
}

static void mail_submit(App *app,RFMailOp op,int forward)
{
  Pane *p=app->pane;
  RFMailView *m=&p->mail;
  if (p->composing || !mail_writable(app,p) || m->pending || m->status) return;
  stop_text(app);
  if (op==MAIL_REVIEW) {
    if (!mail_save(app,p)) return;
    const RFMailDraft *d=m->draft;
    if (strlen(d->fields[MAIL_TO])>1500 || strpbrk(d->fields[MAIL_TO],"\r\n")) { p->notice="Check recipient addresses"; return; }
    if (strlen(d->fields[MAIL_SUBJECT])>500 || strpbrk(d->fields[MAIL_SUBJECT],"\r\n")) { p->notice="Check subject length or line breaks"; return; }
    if (d->quote[0] && strlen(d->quote)+2+strlen(d->fields[MAIL_BODY])>10000) { p->notice="Body and quote exceed 10,000 bytes"; return; }
  }
  RFMailJob *job=calloc(1,sizeof *job);
  if (!job) { p->notice="Mail action unavailable"; return; }
  job->op=op;
  job->target=m->query;
  job->seen=m->unread;
  if (m->draft) job->draft=*m->draft;
  else job->draft.forward=forward;
  if (op==MAIL_QUEUE) memcpy(job->token,m->token,sizeof job->token);
  if (!rf_noc_worker_mail_action(app->noc,job)) {
    free(job);
    p->notice="Busy · try again";
    return;
  }
  m->pending=op;
  p->notice=op==MAIL_DRAFT ? "Preparing draft…" : op==MAIL_REVIEW ? "Preparing review…" :
    op==MAIL_QUEUE ? "Queueing…" : "Updating message…";
}

static void mail_handoff(App *app,Pane *p,int index,unsigned char **bytes,size_t n,int confirmed)
{
  RFMailDocument *d=&p->mail.document;
  RFMailPart *part=d->parts+index;
  char name[RF_FILE_NAME];
  app->dirty=1;
  if (!rf_file_name(name,part->name,*bytes,n)) {
    part->status="File blocked for safety";
    return;
  }
  int row=d->header_rows-d->part_rows+index*2;
  int top=list_top(app),bottom=footer_top(app);
  int y=top+row*MAIL_LINE_HEIGHT-(int)p->lv.pos;
  int height=2*MAIL_LINE_HEIGHT;
  y=SDL_max(top,SDL_min(bottom-height,y));
  RFFileResult result=rf_file_present(app->window,name,*bytes,n,
    pane_x(app,depth_of(app,p))+20,app->viewport_top+y,app->width-40,height,confirmed);
  switch (result) {
    case RF_FILE_CONFIRM:
      d->download=*bytes; *bytes=NULL;
      d->download_length=n; d->download_index=index;
      part->status="Download · tap to save";
      break;
    case RF_FILE_STARTED: part->status=NULL; break;
    case RF_FILE_DOWNLOADING: part->status="Download requested"; break;
    case RF_FILE_NO_VIEWER: part->status="No compatible viewer"; break;
    case RF_FILE_BUSY: part->status="Busy · tap to retry"; break;
    default: part->status="Could not open file · tap to retry"; break;
  }
}

static void mail_open_part(App *app,RFMailView *m,int row)
{
  int i=mail_part_at(&m->document,row);
  if (i<0 || m->status || m->draft || m->confirming || m->opening) return;
  RFMailDocument *d=&m->document;
  if (d->download && i==d->download_index) {
    unsigned char *bytes=d->download; d->download=NULL;
    mail_handoff(app,app->pane,i,&bytes,d->download_length,1);
    free(bytes);
    return;
  }
  mail_download_clear(d);
  RFMailPart *part=d->parts+i;
  if (part->oversized) return;
  RFMailJob *job=calloc(1,sizeof *job);
  if (job) {
    job->target=mail_placement(m);
    job->op=MAIL_ATTACHMENT;
    strcpy(job->part,part->id);
  }
  if (!job || !rf_noc_worker_mail_action(app->noc,job)) {
    free(job);
    part->status="Busy · tap to retry";
  } else {
    m->opening=job;
    part->status="Loading attachment…";
  }
  app->dirty=1;
}

static void mail_part_finished(App *app,Pane *p,RFMailJob *job)
{
  RFMailView *m=&p->mail;
  if (m->opening!=job) return;
  m->opening=NULL;
  RFMailQuery q=mail_placement(m);
  if (p->workspace!=MAIL_READ || strcmp(job->target.account,q.account) ||
      strcmp(job->target.folder,q.folder) || strcmp(job->target.key,q.key)) return;
  for (int i=0;i<m->document.part_count;i++) {
    RFMailPart *part=m->document.parts+i;
    if (strcmp(part->id,job->part)) continue;
    app->dirty=1;
    part->status=job->error;
    if (job->error || pane_layer(p) || m->draft || !job->data) return;
    if (job->external) {
      if (!app->background && !app_layer(app)) mail_handoff(app,p,i,&job->data,job->length,0);
    } else if (job->width) {
      SDL_Texture *image=SDL_CreateTexture(app->renderer,SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STATIC,job->width,job->height);
      if (!image || SDL_UpdateTexture(image,NULL,job->data,4*job->width) ||
          SDL_SetTextureBlendMode(image,SDL_BLENDMODE_BLEND)) {
        destroy_texture(image);
        free(job->data); job->data=NULL;
        if (job->original && !app->background && !app_layer(app))
          mail_handoff(app,p,i,&job->original,job->length,0);
        else part->status="Unable to display image";
        return;
      }
      strcpy(m->filename,part->name);
      p->zoom=(RFPhotoZoom){0};
      m->image=image;
    } else {
      RFReader *r=&p->reader;
      r->file=job->data; job->data=NULL;
      int n=(int)strlen((char *)r->file);
      r->pages=SDL_max(1,(n+RF_FILE_PAGE-1)/RF_FILE_PAGE);
      strcpy(r->sender,part->name);
      if (!reader_file_page(r,0)) { reader_close(r); part->status="Unable to display text"; }
    }
    return;
  }
}

static int mail_activate(App *app,int id)
{
  Pane *p=app->pane;
  RFMailView *m=&p->mail;
  if (m->pending || (m->loading && id!=ELEM_BACK)) return 1;
  if (id>=ELEM_ROWS) { mail_open_part(app,m,id-ELEM_ROWS); return 1; }
  // @relation(RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_start, role=Implementation)
  if (id==ELEM_MAIL_THREAD || (m->query.thread && id!=ELEM_BACK)) {
    if (m->draft || m->confirming || !m->local) return 1;
    if (id==ELEM_MAIL_THREAD) {
      char root[RF_ID_SIZE];
      strcpy(root,m->query.key);
      m->query.thread=!m->query.thread;
      m->members=0;
      mail_request(app,MAIL_READ,root);
    } else {
      int next=m->query.thread+(id==ELEM_MAIL_NEXT)-(id==ELEM_MAIL_PREV);
      if (next!=m->query.thread && next>=1 && next<=m->members) {
        m->query.thread=next;
        rf_list_reset(&p->lv);
        if (!mail_project(app,p,0)) mail_unavailable(p);
        else mail_member_refresh(app,p);
        app->dirty=1;
      }
    }
    return 1;
  }
  // @relation(RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_end)
  if (id==ELEM_BACK && (m->draft || m->confirming)) id=ELEM_MAIL_CANCEL;
  if (id==ELEM_BACK) return 0;
  app->dirty=1;
  if (id==ELEM_MAIL_CANCEL) {
    p->notice=NULL;
    if (m->confirming) m->confirming=0;
    else if (m->token[0]) mail_end_review(app);
    else if (m->draft && mail_save(app,p)) { mail_close_draft(app); p->notice="Draft saved on this device"; }
  } else if (id==ELEM_MAIL_CONFIRM) {
    if (m->confirming) {
      m->confirming=0;
      if (trash_allowed(app)) mail_submit(app,MAIL_TRASH,0);
      else p->notice="Message changed · check before retrying";
    } else if (m->token[0]) mail_submit(app,MAIL_QUEUE,0);
  } else if (m->draft) {
    if (m->token[0]) return 1;
    if (id==ELEM_COMPOSER) { p->notice=NULL; p->writing=1; start_text(app,composer_box(app)); }
    else if (id>=ELEM_MAIL_FIELD && id<ELEM_MAIL_FIELD+MAIL_FIELDS && !p->composing && mail_save(app,p))
      mail_edit_field(app,id-ELEM_MAIL_FIELD);
    else if (id==ELEM_MAIL_REVIEW) mail_submit(app,MAIL_REVIEW,0);
  } else if (!m->confirming) {
    if (id==ELEM_MAIL_DELETE && mail_destination(app,"trash")) { m->confirming=1; p->trash_target=m->query; p->notice=NULL; }
    else if (id==ELEM_MAIL_ARCHIVE && mail_destination(app,"archive")) mail_submit(app,MAIL_ARCHIVE,0);
    else if (id==ELEM_MAIL_READ) mail_submit(app,MAIL_SEEN,0);
    else if (id==ELEM_MAIL_REPLY || id==ELEM_MAIL_FORWARD) mail_submit(app,MAIL_DRAFT,id==ELEM_MAIL_FORWARD);
  }
  return 1;
}

static void mail_finished(App *app,RFMailJob *job)
{
  Pane *p=&app->panes[app->leaf];
  RFMailView *m=&p->mail;
  if (job->op==MAIL_ATTACHMENT) { mail_part_finished(app,p,job); return; }
  if (p->workspace!=MAIL_READ || m->pending!=job->op || strcmp(m->query.account,job->target.account) ||
      strcmp(m->query.folder,job->target.folder) || strcmp(m->query.key,job->target.key)) return;
  app->pane=p;
  m->pending=MAIL_IDLE;
  p->pressed=ELEM_NONE;
  p->notice=NULL;
  m->confirming=0;
  if (job->op==MAIL_QUEUE) {
    mail_end_review(app);
    if (job->ok) {
      int cleared=mail_saved(app,m->draft,1);
      mail_close_draft(app);
      p->notice=cleared<0 ? "Queued · local draft not cleared" : "Queued · delivery not confirmed";
    } else p->notice=job->expired ? "Review expired · review again" : "Queue uncertain · check Outbox first";
  } else if (!job->ok) {
    p->notice=job->op==MAIL_DRAFT ? "Draft unavailable · try NOC Mail" :
      job->op==MAIL_REVIEW ? "Review failed · check draft" : "Change unconfirmed · refresh before retry";
  } else if (job->op==MAIL_DRAFT) {
    RFMailDraft *d=malloc(sizeof *d);
    if (!d) { p->notice="Draft unavailable"; return; }
    *d=job->draft;
    if (mail_saved(app,d,0)<0) { free(d); p->notice="Cannot load local draft"; return; }
    m->draft=d;
    mail_edit_field(app,d->forward ? MAIL_TO : MAIL_BODY);
  } else if (job->op==MAIL_REVIEW) {
    /* The preview owns a snapshot, never the underlying message document or
     * its scroll position. Only expose Queue once both snapshot and token exist. */
    if (!job->token[0] || !job->preview[0] || !m->draft) { p->notice="Review unavailable"; return; }
    p->reader.text=sqlite3_mprintf("%s\n\n%s",m->query.account,job->preview);
    if (!p->reader.text) { p->notice="Review unavailable"; return; }
    memcpy(m->token,job->token,sizeof m->token);
  } else {
    Pane *list=&app->panes[app->leaf-1];
    RFMailView *l=&list->mail;
    list->pressed=ELEM_NONE;
    for (int i=0;i<l->count;++i) if (!strcmp(l->rows[i].id,m->query.key)) {
      if (job->op==MAIL_SEEN) l->rows[i].unread=!job->seen;
      else {
        --l->count;
        memmove(l->rows+i,l->rows+i+1,(size_t)(l->count-i)*sizeof *l->rows);
        mail_list_size(list);
      }
      break;
    }
    rf_noc_mail_refresh(app->noc);
    if (job->op==MAIL_SEEN) {
      m->unread=!job->seen;
      p->notice=job->queued ? "Read state queued for sync" : "Read state updated";
    } else if (go(app,app->leaf-1)) {
      select_screen(app);
      list->notice=job->queued ? "Move queued for sync" : "Message moved";
    }
  }
}
#endif
