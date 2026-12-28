#ifndef RF_REC_VIEW_H
#define RF_REC_VIEW_H
#ifdef RF_NOC_CLIENT
// @relation(RF-SW-REC-011, scope=range_start, role=Implementation)
static int go(App *app,int next);
static void select_screen(App *app);
static void rec_invalidate(App *app)
{
  for (int i=LIST;i<=app->leaf;i++) if (app->panes[i].module==RF_REC) app->panes[i].rec.valid=0;
  app->dirty=1;
}
static void rec_mark(App *app,Pane *p,int seen,int bulk)
{
  if (!app->writable || !app->networked) return;
  if (!rf_rec_queue(&app->store,p->thread,seen,bulk ? p->rec.scope_cursor : NULL)) {
    p->notice=bulk ? "List changed · Check it and retry" : "Could not queue reading state";
    rec_invalidate(app); return;
  }
  p->rec.seen=seen;
  p->rec.pending=1;
  rec_invalidate(app);
}
static int rec_declared(void *owner,const char *asset)
{
  App *a=owner;
  return rf_rec_asset(&a->store,a->pane->thread,a->pane->rec.ref,asset);
}

static void rec_reader(App *app,Pane *p)
{
  RFRecView *v=&p->rec;
  sqlite3_stmt *s=rec_query(&app->store,"SELECT i.title,i.publisher,i.author,i.stamp,i.url,i.kind,i.ref,i.seen,b.body,"
    "EXISTS(SELECT 1 FROM rec_pending WHERE id=i.id) FROM rec_visible i LEFT JOIN rec_bodies b ON b.ref=i.ref WHERE i.id=?1",p->thread);
  int loaded=0;
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    char age[32]="";
    fmt_age(age,sizeof age,sqlite3_column_int64(s,3)/1000);
    sqlite3_snprintf(sizeof p->title,p->title,"%!.128s",rec_column(s,0));
    sqlite3_snprintf(sizeof v->details,v->details,"%!.32s · %s  %!.28s",rec_column(s,1),age,rec_column(s,2));
    sqlite3_snprintf(sizeof v->url,v->url,"%s",rec_column(s,4));
    v->seen=sqlite3_column_int(s,7); v->pending=sqlite3_column_int(s,9);
    const char *kind=rec_column(s,5), *ref=rec_column(s,6);
    RFDocState state=rf_rec_doc_state(&app->store,p->thread,ref);
    if (state!=RF_DOC_STALE && state!=RF_DOC_READY) {
      sqlite3_snprintf(sizeof v->status,v->status,"%s",document_state(state));
    } else if (sqlite3_column_type(s,8)!=SQLITE_NULL) {
      int anchor=(int)p->lv.pos/RF_MD_LINE-4,old=anchor;
      if (!v->loaded || strcmp(ref,v->ref) || v->doc_state!=state) {
        sqlite3_snprintf(sizeof v->ref,v->ref,"%s",ref);
        v->doc_state=state;
        loaded=state==RF_DOC_READY ?
          rf_md_article(&v->document,rec_column(s,8),app->width,rec_declared,app) :
          rf_md_literal(&v->document,rec_column(s,8),app->width);
      } else if (v->document.width!=app->width) {
        loaded=rf_md_reflow(&v->document,app->width,&anchor);
        if (loaded) p->lv.pos+=(anchor-old)*RF_MD_LINE;
      } else loaded=1;
      sqlite3_snprintf(sizeof v->status,v->status,"%s",!loaded ? "Article too complex" :
        state==RF_DOC_STALE ? document_state(state) : !strcmp(kind,"link") ?
        "Link only · Open original" : !strcmp(kind,"summary") ? "Feed summary" : "");
    } else strcpy(v->status,app->sync.rec.state<0 ? "Not cached · Offline" : "Loading article…");
  } else { v->automatic=0; v->url[0]=0; strcpy(v->status,"Article unavailable"); }
  sqlite3_finalize(s);
  if (!loaded) rf_markdown_clear(&v->document);
  v->loaded=loaded;
  p->count=4+(loaded ? v->document.rows : 0);
  if (loaded && v->automatic) {
    v->automatic=0;
    if (!v->seen && app->writable && !strcmp(v->status,"Link only · Open original")) return;
    if (!v->seen && app->writable) rec_mark(app,p,1,0);
  }
}
static int rec_cached_picture(App *app,const Pane *p,const char *url,int request)
{
  if (!url || strncmp(url,"rec:",4) || !rf_rec_asset(&app->store,p->thread,p->rec.ref,url+4))
    return -1;
  char key[MEDIA_KEY_SIZE],event[136];
  snprintf(event,sizeof event,"rec:%s:%s",p->rec.ref,url+4);
  if (rf_media_key_of(key,sizeof key,p->thread,event,-1)) return -1;
  int slot=media_cache_find(app,key);
  if (slot<0 && request && !media_failed(app,key)) rf_noc_worker_media_request(app->noc,p->thread,event,-1);
  return slot;
}
static void rec_prepare(App *app)
{
  Pane *p=app->pane;
#ifdef RF_HELM_MEDIA
  if (p->workspace==REC_MEDIA) { media_prepare(app); return; }
#endif
  RFRecView *v=&p->rec;
  int reader=p->workspace==REC_READER;
  unsigned revision=app->sync.rec_revision+(reader ? app->sync.rec_body_revision : 0);
  if (!v->valid || (!p->down && (v->revision!=revision || (reader && v->loaded && v->document.width!=app->width)))) {
    v->valid=1; v->revision=revision;
    if (reader) rec_reader(app,p);
    else {
      int first=(int)(p->lv.pos/60),slot=first-v->first;
      if (p->workspace==REC_ITEMS && first>0 && slot>=0 && slot<v->n) {
        int pos=rec_position(&app->store,p->thread,v->rows[slot].id);
        p->lv.pos+=(pos-first)*60.0;
      }
      if (rf_store_cursor_get(&app->store,RF_REC,v->scope_cursor)!=SQLITE_OK) v->scope_cursor[0]=0;
      v->pending=rec_scalar(&app->store,"SELECT EXISTS(SELECT 1 FROM rec_pending)","");
      p->count=rec_count(&app->store,p->thread);
      v->n=0;
      p->generation=++app->next_generation;
      v->status[0]=0;
      if (p->workspace==REC_SOURCES) {
        /* Materialize the menu once per revision, never per scroll page. */
        RFRecRow *menu=calloc((size_t)p->count,sizeof *menu);
        int n=menu ? rec_fetch(&app->store,menu,(int)p->count,"",0,(RFRecSeek){0}) : -1;
        free(v->menu);
        v->menu=menu;
        if (n>=0) p->count=n;
        else { p->count=0; p->notice="Could not load subscriptions"; }
        sqlite3_stmt *s=rec_query(&app->store,"SELECT status FROM rec_state WHERE stage=0","");
        const char *status=s && sqlite3_step(s)==SQLITE_ROW ? rec_column(s,0) : "";
        if (!strcmp(status,"invalid")) strcpy(v->status,"Invalid OPML · Last good subscriptions retained");
        else if (!strcmp(status,"setup")) strcpy(v->status,"Add rec/subscriptions.opml to get started");
        else if (!*status) strcpy(v->status,"Waiting for subscriptions…");
        sqlite3_finalize(s);
      }
    }
    app->dirty=1;
  }
  RFRange visible=rf_list_range(&p->lv,list_height(app),pane_row_height(p),total_rows(app));
  if (reader) {
    if (!v->loaded) return;
    RFMarkdown *d=&v->document;
    for (int i=rf_md_first(d,(int)visible.first-10);i<d->count && d->runs[i].row<(int)visible.end-4;i++)
      if (d->runs[i].image)
        d->runs[i].texture=1+rec_cached_picture(app,p,d->runs[i].url,1);
  } else if (p->workspace==REC_ITEMS && prefetch_page(app,visible,1)) return;
  else if ((int)visible.first<v->first || (int)visible.end>v->first+v->n) {
    int first=visible.first>WIN_OVER ? (int)visible.first-WIN_OVER : 0;
    if (p->workspace==REC_ITEMS) rec_window(&app->store,v,p->thread,first);
    else if (v->menu && first<p->count) {
      v->first=first;
      v->n=SDL_min(WIN_ROWS,(int)p->count-first);
      memcpy(v->rows,v->menu+first,v->n*sizeof *v->menu);
    }
  }
}
static void rec_draw(App *a,Pane *p,int row,int x,int y,int width,RFState state)
{
#ifdef RF_HELM_MEDIA
  if (p->workspace==REC_MEDIA) { media_draw(a,p,row,x,y,width,state); return; }
#endif
  RFRecView *v=&p->rec;
  if (p->workspace!=REC_READER) {
    int slot=row-v->first;
    if (slot<0 || slot>=v->n) return;
    const RFRecRow *r=&v->rows[slot];
    const Pane *child=cell_destination(a,p);
    RFCell cell={.style=RF_CELL_SUBTITLE,.title=r->title,.subtitle=r->sub,
      .accessory=CELL_DISCLOSE,.selected=child && !strcmp(child->thread,r->id)};
    char count[16];
    if (p->workspace==REC_SOURCES) {
      static const RFIcon icons[]={
        [REC_ALL]=RF_ICON_NEWS, [REC_UNREAD]=RF_ICON_DOT, [REC_HISTORY]=RF_ICON_CLOCK,
        [REC_FOLDER]=RF_ICON_FOLDER, [REC_FEED]=RF_ICON_NEWS
      };
      snprintf(count,sizeof count,"%d",r->unread);
      cell.value=count;
      cell.style=*r->sub ? RF_CELL_SUBTITLE : RF_CELL_STANDARD;
      cell.subtitle_tone=CELL_ALERT;
      cell.image=CELL_SYMBOL;
      cell.icon=icons[r->role];
      cell.emphasized=r->role!=REC_FEED;
      cell.muted_icon=!cell.emphasized;
      cell.divider=r->divider;
    } else {
      cell.image=CELL_MARKER;
      cell.unread=r->unread;
    }
    rf_cell_draw(&a->ui,(SDL_Rect){x,y,width,RF_CELL_HEIGHT},cell,state);
    return;
  }
  if (row<4) {
    if (!row) rf_label(&a->ui,p->title,x+18,y,width-36,2,RF_ROW_TITLE);
    if (row==2) rf_label(&a->ui,v->details,x+18,y,width-36,1,RF_NOTE_MUTED);
    if (row==3) rf_label(&a->ui,v->status,x+18,y,width-36,1,RF_ACCENT);
    return;
  }
  const RFMarkdown *d=&v->document;
  row-=4;
  document_row(a,&v->document,row,x+20,y,width-40,NULL,NULL);
  for (int i=rf_md_first(d,row-5);i<d->count && d->runs[i].row<=row;i++) {
    const RFMarkdownRun *r=&d->runs[i];
    if (r->image) {
      int slot=r->texture-1;
      /* A slot can be recycled between preparation and an outgoing frame. */
      if (slot>=0 && rec_cached_picture(a,p,r->url,0)==slot) {
        double scale=fmin((width-40.0)/a->media_w[slot],136.0/a->media_h[slot]);
        int w=(int)(a->media_w[slot]*scale),h=(int)(a->media_h[slot]*scale);
        SDL_Rect dest={x+(width-w)/2,y-(row-r->row)*24,w,h};
        SDL_Rect clip,old; SDL_RenderGetClipRect(a->renderer,&old);
        SDL_Rect slice={x,y,width,24};
        int clipped=old.w>0 && old.h>0;
        if (!clipped || SDL_IntersectRect(&slice,&old,&clip)) {
          SDL_RenderSetClipRect(a->renderer,clipped ? &clip : &slice);
          SDL_RenderCopy(a->renderer,a->media_tex[slot],NULL,&dest);
          SDL_RenderSetClipRect(a->renderer,clipped ? &old : NULL);
        }
      }
    }
  }
}
static void rec_controls(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  int reader=p->workspace==REC_READER;
  int bulk=p->workspace==REC_ITEMS && strlen(p->thread)==64;
  SDL_Rect box=toolbar_box(a);
  if (!reader && !bulk) return;
  if (reader) {
    box.w=(box.w-8)/2;
    rf_control(pass,(RFControl){.id=ELEM_REC_ORIGINAL,.title="Original ↗",
      .frame=box,.disabled=!rf_external_link(p->rec.url)});
    box.x+=box.w+8;
  }
  rf_control(pass,(RFControl){.id=ELEM_REC_READ,.title=bulk ? "Mark all read" : p->rec.seen ? "Mark unread" : "Mark read",
    .frame=box,.disabled=!a->writable || (reader ? !p->rec.loaded : !p->count)});
}
static int rec_open(App *a,const char *id,const char *name,int article,int automatic)
{
  if (strlen(id)>64 || !go(a,depth_of(a,a->pane)+1)) return 0;
  Pane *p=a->pane;
  p->workspace=article ? REC_READER : REC_ITEMS;
  p->rec.automatic=automatic;
  strcpy(p->thread,id);
  sqlite3_snprintf(sizeof p->title,p->title,"%s",name);
  select_screen(a); rec_prepare(a); return 1;
}
static void rec_activate(App *a,int id)
{
  Pane *p=a->pane;
#ifdef RF_HELM_MEDIA
  if (p->workspace==REC_MEDIA) { media_activate(a,id); return; }
#endif
  RFRecView *v=&p->rec;
  if (id==ELEM_REC_READ) {
    int bulk=p->workspace==REC_ITEMS;
    rec_mark(a,p,bulk || !v->seen,bulk); return;
  }
  const char *url=id==ELEM_REC_ORIGINAL ? v->url : NULL;
  int row=id-ELEM_ROWS;
  if (row>=0 && p->workspace!=REC_READER) {
    int i=row-v->first;
    if (i>=0 && i<v->n) (void)rec_open(a,v->rows[i].id,v->rows[i].title,p->workspace==REC_ITEMS,1);
    return;
  }
  open_document_url(a,url);
}
// @relation(RF-SW-REC-011, scope=range_end)
#endif
#endif
