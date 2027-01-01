#ifndef RF_REC_VIEW_H
#define RF_REC_VIEW_H
#ifdef RF_NOC_CLIENT
// @relation(RF-SW-REC-011, RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static int go(App *app,int next);
static void select_screen(App *app);
static void rec_invalidate(App *app)
{
  for (int i=LIST;i<=app->leaf;i++) if (app->panes[i].module==RF_REC) app->panes[i].rec.valid=0;
  app->dirty=1;
}
#ifdef RF_HELM_MEDIA
#include "rec_podcast_view.h"
#endif
static int rec_header(const Pane *p) { return p->rec.podcast ? 6 : 4; }
static int rec_can_mark(const App *a,const Pane *p,int bulk)
{
#ifdef RF_HELM_MEDIA
  if (p->rec.podcast && (a->sync.rec_absent || podcast_rejected(a))) return 0;
#endif
  return a->networked && a->sync.rec.state!=RF_UNAUTHORIZED &&
    (bulk ? p->workspace==REC_ITEMS && *p->rec.snapshot.cursor && p->count && !a->sync.rec_absent :
      p->workspace==REC_READER && (p->rec.podcast ? p->rec.present : p->rec.loaded));
}
static void rec_mark(App *app,Pane *p,int seen,int bulk)
{
  if (!rec_can_mark(app,p,bulk)) return;
  const char *scope=p->thread;
  if (bulk && !rf_rec_id(scope)) {
    if (!strcmp(scope,"in-progress")) scope="podcast-progress";
    else if (!strcmp(scope,"all") || !strcmp(scope,"up-next") || !strcmp(scope,"unread"))
      scope=p->rec.podcast ? "podcast-all" : "news-all";
    else return;
  }
  if (!rf_rec_queue(&app->store,scope,seen,bulk ? p->rec.snapshot.cursor : NULL)) {
    p->notice=bulk ? "List changed · Check it and retry" : p->rec.podcast ?
      "Could not queue played state" : "Could not queue reading state";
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
  char sql[1024];
  sqlite3_snprintf(sizeof sql,sql,"SELECT i.title,%s,i.author,i.stamp,i.url,i.kind,i.ref,i.seen,b.body,"
    "EXISTS(SELECT 1 FROM rec_pending WHERE id=i.id) FROM rec_visible i LEFT JOIN rec_bodies b ON b.ref=i.ref "
    "%s WHERE i.id=?1 %s",v->podcast ? "h.title" : "i.publisher",
    v->podcast ? "JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.known=1" : "",
    v->podcast ? "" : "AND (i.active=1 OR i.source IN (SELECT id FROM rec_news_known WHERE stage=0))");
  sqlite3_stmt *s=rec_query(&app->store,sql,p->thread);
  int loaded=0,header=rec_header(p);
  v->present=s && sqlite3_step(s)==SQLITE_ROW;
  if (v->present) {
    char age[32]="";
    fmt_age(age,sizeof age,sqlite3_column_int64(s,3)/1000);
    heading_copy(p->title,rec_column(s,0));
    if (!*p->title) strcpy(p->title,v->podcast ? "Untitled Episode" : "Untitled Article");
    heading_copy(v->publisher,rec_column(s,1));
    sqlite3_snprintf(sizeof v->details,v->details,"%!.32s · %s  %!.28s",rec_column(s,1),age,rec_column(s,2));
    sqlite3_snprintf(sizeof v->url,v->url,"%s",rec_column(s,4));
    v->seen=sqlite3_column_int(s,7); v->pending=sqlite3_column_int(s,9);
    const char *kind=rec_column(s,5), *ref=rec_column(s,6);
    char revision[RF_DOC_REV_SIZE];
    RFDocState state=rf_rec_doc_version(&app->store,p->thread,ref,revision);
    if (state!=RF_DOC_STALE && state!=RF_DOC_READY) {
      sqlite3_snprintf(sizeof v->status,v->status,"%s",document_state(state));
    } else if (sqlite3_column_type(s,8)!=SQLITE_NULL) {
      int anchor=(int)p->lv.pos/RF_MD_LINE-header,old=anchor;
      if (!v->loaded || strcmp(ref,v->ref) || v->doc_state!=state || strcmp(revision,v->doc_revision)) {
        sqlite3_snprintf(sizeof v->ref,v->ref,"%s",ref);
        strcpy(v->doc_revision,revision);
        v->doc_state=state;
        loaded=rf_md_reading(&v->document,rec_column(s,8),app->width,
                             state==RF_DOC_READY,rec_declared,app);
      } else if (v->document.width!=app->width) {
        loaded=rf_md_reflow(&v->document,app->width,&anchor);
        if (loaded) p->lv.pos+=(anchor-old)*RF_MD_LINE;
      } else loaded=1;
      sqlite3_snprintf(sizeof v->status,v->status,"%s",!loaded ? (v->podcast ? "Notes too complex" : "Article too complex") :
        !strcmp(kind,"link") ?
        "Link only · Open original" : !strcmp(kind,"summary") ? "Feed summary" : "");
    } else strcpy(v->status,app->sync.rec.state<0 ? "Unavailable while offline" : v->podcast ? "Loading notes…" : "Loading article…");
  } else {
    v->automatic=v->pending=0; v->url[0]=0;
    p->title[0]=v->publisher[0]=v->details[0]=0;
    strcpy(v->status,v->podcast ? "Episode unavailable" : "Article unavailable");
  }
  sqlite3_finalize(s);
#ifdef RF_HELM_MEDIA
  if (v->podcast) {
    rec_podcast_selected(&app->store,v,p->thread);
    if (v->episode.file==POD_READY) {
      RFMediaCopy local;
      if (rf_podcast_copy(&app->store,p->thread,&local)!=1) v->episode.file=POD_CHECKING;
    }
  }
#endif
  if (!loaded) rf_markdown_clear(&v->document);
  v->loaded=loaded;
  p->count=header+(loaded ? v->document.rows : 0);
  /* Only a deliberate News open can mark read; notes never do. */
  if (!v->podcast && loaded && v->automatic) {
    v->automatic=0;
    if (!v->seen && !strcmp(v->status,"Link only · Open original")) return;
    if (!v->seen) rec_mark(app,p,1,0);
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
static int rec_covers(const RFRecView *v,RFRange visible)
{
  return visible.first>=visible.end || ((int)visible.first>=v->first && (int)visible.end<=v->first+v->n);
}

static void rec_visible_window(App *app)
{
  Pane *p=app->pane;
  RFRecView *v=&p->rec;
  RFRange visible=rf_list_range(&p->lv,list_height(app),pane_row_height(p),total_rows(app));
  if (rec_covers(v,visible)) return;
  int first=SDL_min(SDL_max(0,(int)visible.first-WIN_OVER),SDL_max(0,p->count-WIN_ROWS));
  rec_window(&app->store,v,p->thread,first,SDL_min(WIN_ROWS,p->count-first));
}

static void rec_refresh_collection(App *app)
{
  Pane *p=app->pane;
  RFRecView *v=&p->rec;
  /* Count, anchor, bulk cursor and initial rows belong to one WAL snapshot. */
  RFRecSnapshot snapshot;
  if (sqlite3_exec(app->store.db,"BEGIN",NULL,NULL,NULL)!=SQLITE_OK) { v->valid=0; return; }
  if (!rec_snapshot_read(&app->store,&snapshot)) {
    rf_store_rollback(&app->store);
    v->valid=0;
    return;
  }
  v->pending=rec_snapshot_pending(&snapshot,v->podcast);
  v->motion_check=v->page_stale=0;
  if (app->loader && v->n && rec_same_page(&v->snapshot,&snapshot,v->podcast,p->thread)) {
    /* Same rank/count, but the requested position can still lack a page. */
    rec_visible_window(app);
    if (rf_store_commit(&app->store)!=SQLITE_OK) {
      rf_store_rollback(&app->store);
      v->valid=0;
    }
    return;
  }
  int first=(int)(p->lv.pos/RF_CELL_HEIGHT),slot=first-v->first;
  if (p->workspace==REC_ITEMS && slot>=0 && slot<v->n) {
    int pos=rec_collection_position(&app->store,p->thread,v->rows[slot].id,v->podcast);
    if (pos>=0) p->lv.pos+=(pos-first)*(double)RF_CELL_HEIGHT;
  }
  p->count=rec_list_summary(&app->store,p->thread,v->podcast,&v->unread_count);
  /* A publication can remove even the anchor and put the requested
   * position past the new end. Settle to the new extent before filling. */
  double max=fmax(0.,(double)p->count*RF_CELL_HEIGHT-list_height(app));
  p->lv.pos=fmax(0.,fmin(p->lv.pos,max));
  v->n=0;
  p->generation=++app->next_generation;
  strcpy(v->status,p->workspace==REC_SOURCES ? rec_collection_status(&app->store,v->podcast) : "");
  rec_visible_window(app);
  if (rf_store_commit(&app->store)!=SQLITE_OK) {
    rf_store_rollback(&app->store);
    v->valid=0;
  }
  v->snapshot=snapshot;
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
  int moving=!reader && rec_page_motion(app);
  if (!moving && (!v->valid || (!p->down && (v->revision!=revision ||
      (reader && v->loaded && v->document.width!=app->width))))) {
    v->valid=1; v->revision=revision;
    if (reader) {
      rec_snapshot_read(&app->store,&v->snapshot);
      rec_reader(app,p);
    }
    else rec_refresh_collection(app);
    app->dirty=1;
  }
  RFRange visible=rf_list_range(&p->lv,list_height(app),pane_row_height(p),total_rows(app));
  if (reader) {
#ifdef RF_HELM_MEDIA
    if (v->podcast && visible.first<3) (void)podcast_picture(app,p->thread,&v->episode,1);
#endif
    if (!v->loaded) return;
    RFMarkdown *d=&v->document;
    int header=rec_header(p);
    for (int i=rf_md_first(d,(int)visible.first-header-6);i<d->count && d->runs[i].row<(int)visible.end-header;i++)
      if (d->runs[i].image)
        d->runs[i].texture=1+rec_cached_picture(app,p,d->runs[i].url,1);
  } else {
    int prefetched=prefetch_page(app,visible,v->podcast ? 2 : 1);
    if (!moving && v->motion_check && prefetched>=0) {
      /* A commit after the last moving handoff may have produced no wake.
       * Do not rely on the periodic poll to repair the resting viewport. */
      RFRecSnapshot latest;
      if (sqlite3_get_autocommit(app->store.db) && rec_snapshot_read(&app->store,&latest)) {
        v->motion_check=0;
        v->pending=rec_snapshot_pending(&latest,v->podcast);
        if (!rec_same_page(&v->snapshot,&latest,v->podcast,p->thread)) prefetched=-1;
      }
    }
    /* Without a loader, keep paging even during motion, but only on a
     * window miss. Never pair a new page with an old count. */
    if ((!moving && prefetched<0) || ((!moving || !app->loader) && !rec_covers(v,visible)))
      rec_refresh_collection(app);
    if (moving) v->motion_check=1; /* Still check for commits after the last input. */
#ifdef RF_HELM_MEDIA
    if (v->podcast && p->workspace==REC_ITEMS) {
      RFListView shown;
      visible=rf_list_range(list_presented(app,&shown),list_height(app),pane_row_height(p),total_rows(app));
      for (int row=SDL_max((int)visible.first,v->first);row<SDL_min((int)visible.end,v->first+v->n);++row) {
        const RFRecRow *r=&v->rows[row-v->first];
        (void)podcast_picture(app,r->id,&r->episode,1);
      }
    }
#endif
  }
}
static int rec_view_matches(const Pane *p,const RFRecSnapshot *current)
{
  const RFRecView *v=&p->rec;
  const RFRecSnapshot *old=&v->snapshot;
  if (p->workspace==REC_MEDIA) return rec_same_catalog(old,current) && old->news==current->news &&
    old->podcast_active==current->podcast_active;
  if (p->workspace==REC_READER)
    return rec_same_catalog(old,current) && (v->podcast ?
      old->podcast==current->podcast && old->files==current->files : old->news==current->news);
  return rec_same_page(old,current,v->podcast,p->thread);
}

/* External overlay/cache commits need not have a network sync notification.
 * Poll once for visible REC panes, outside draw, and defer during motion. */
static void rec_poll_ui(App *a)
{
  Uint32 now=SDL_GetTicks();
  if (a->background || !a->networked || !SDL_TICKS_PASSED(now,a->rec_poll) ||
      !sqlite3_get_autocommit(a->store.db)) return;
  unsigned visible=0;
  for (int i=LIST;i<=a->leaf;++i) {
    const Pane *p=&a->panes[i];
    if (p->module!=RF_REC || !p->rec.valid) continue;
    if (!a->multi && i!=a->leaf) continue;
    if (a->multi && (pane_x(a,i)+a->width<=0 || pane_x(a,i)>=a->viewport_w)) continue;
    if (p->down || p->lv.fling || p->lv.bar) return;
    visible|=1u<<i;
  }
  if (!visible) return;
  a->rec_poll=now+500;
  RFRecSnapshot current;
  if (!rec_snapshot_read(&a->store,&current)) return;
  for (int i=LIST;i<=a->leaf;++i) if (visible&(1u<<i)) {
    Pane *p=&a->panes[i];
    RFRecView *v=&p->rec;
    if (!rec_view_matches(p,&current)) { v->valid=0; a->dirty=1; }
    if (p->workspace==REC_ITEMS || p->workspace==REC_SOURCES) {
      int pending=rec_snapshot_pending(&current,v->podcast);
      if (pending!=v->pending) { v->pending=pending; a->dirty=1; }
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
    char count[32];
    if (p->workspace==REC_SOURCES) {
      static const RFIcon icons[]={
        [REC_ALL]=RF_ICON_LIST, [REC_UNREAD]=RF_ICON_DOT,
        [REC_UP_NEXT]=RF_ICON_STEP, [REC_PROGRESS]=RF_ICON_CLOCK
      };
      snprintf(count,sizeof count,"%d",r->unread);
      cell.value=r->role!=REC_ALL && r->unread ? count : NULL;
      cell.style=*r->sub ? RF_CELL_SUBTITLE : RF_CELL_STANDARD;
      cell.subtitle_tone=CELL_ALERT;
      if (r->role!=REC_FOLDER && r->role!=REC_FEED) {
        cell.image=CELL_SYMBOL;
        cell.icon=icons[r->role];
      }
      cell.emphasized=r->role!=REC_FEED;
      cell.divider=r->divider;
    } else {
      cell.image=CELL_MARKER;
      cell.unread=r->unread;
#ifdef RF_HELM_MEDIA
      if (v->podcast) {
        cell.style=RF_CELL_SUMMARY;
        cell.detail=podcast_file_label(a,&r->episode);
        if (r->episode.position>0 || r->episode.duration>0) {
          char position[32],duration[32];
          podcast_clock(position,r->episode.position);
          podcast_clock(duration,r->episode.duration);
          if (r->episode.position>0 && r->episode.duration>0)
            snprintf(count,sizeof count,"%.14s/%.14s",position,duration);
          else strcpy(count,r->episode.position>0 ? position : duration);
          cell.value=count;
        }
        int art=podcast_picture(a,r->id,&r->episode,0);
#ifdef RF_BENCH_ARTWORK
        if (r->episode.artwork[0]) bench_art_draw(!strcmp(p->thread,"up-next") ? ART_QUEUE : ART_ALL,art>=0);
#endif
        if (art>=0) { cell.image=CELL_RASTER; cell.texture=a->media_tex[art]; }
      }
#endif
    }
    rf_cell_draw(&a->ui,(SDL_Rect){x,y,width,RF_CELL_HEIGHT},cell,state);
    return;
  }
  int header=rec_header(p);
  if (row<header) {
    if (!row) {
      int inset=18;
#ifdef RF_HELM_MEDIA
      if (v->podcast) {
        int art=podcast_picture(a,p->thread,&v->episode,0);
        if (art>=0 && a->media_w[art]>0 && a->media_h[art]>0) {
          double scale=40.0/SDL_max(a->media_w[art],a->media_h[art]);
          SDL_Rect box={x+18,y,(int)(a->media_w[art]*scale),(int)(a->media_h[art]*scale)};
          SDL_RenderCopy(a->renderer,a->media_tex[art],NULL,&box);
          inset+=48;
        }
      }
#endif
      rf_label(&a->ui,p->title,x+inset,y,width-inset-18,2,RF_ROW_TITLE);
    }
    if (row==2) rf_label(&a->ui,v->details,x+18,y,width-36,1,RF_NOTE_MUTED);
#ifdef RF_HELM_MEDIA
    if (v->podcast) podcast_notes_status(a,p,row,x,y,width);
#endif
    if (row==header-1) rf_label(&a->ui,v->status,x+18,y,width-36,1,RF_ACCENT);
    return;
  }
  const RFMarkdown *d=&v->document;
  row-=header;
  document_row(a,&v->document,row,x+20,y,width-40,NULL,NULL);
  for (int i=rf_md_first(d,row-5);i<d->count && d->runs[i].row<=row;i++) {
    const RFMarkdownRun *r=&d->runs[i];
    if (r->image) {
      int slot=r->texture-1;
      if (slot<0) continue;
      /* The prepared slot is only a hint. Revalidate on the first painted
       * slice, including outgoing panes. Slots are owned by the UI thread
       * and don't change between slices in this paint. */
      if (v->painted_art.frame!=a->frame || v->painted_art.serial!=d->serial || v->painted_art.run!=i) {
        v->painted_art.frame=a->frame;
        v->painted_art.serial=d->serial;
        v->painted_art.run=i;
        v->painted_art.slot=rec_cached_picture(a,p,r->url,0);
      }
      if (v->painted_art.slot==slot) {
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
  int bulk=p->workspace==REC_ITEMS;
  SDL_Rect box=toolbar_box(a);
  if (!reader && !bulk) return;
  if (reader) {
#ifdef RF_HELM_MEDIA
    if (p->rec.podcast) {
      podcast_notes_controls(a,pass,box);
      box.y-=36;
    }
#endif
    box.w=(box.w-8)/2;
    rf_control(pass,(RFControl){.id=ELEM_REC_ORIGINAL,.title="Original ↗",
      .frame=box,.disabled=!rf_external_link(p->rec.url),
      .icon_label="Original",.trailing_icon=RF_ICON_NORTH_EAST});
    box.x+=box.w+8;
  }
  int enabled=rec_can_mark(a,p,bulk);
  if (bulk) {
    box.w=(box.w-8)/2;
    rf_control(pass,(RFControl){.id=ELEM_REC_READ,.title=p->rec.podcast ? "Mark All Played" : "Mark All Read",
      .frame=box,.disabled=!enabled || !p->rec.unread_count});
    box.x+=box.w+8;
    rf_control(pass,(RFControl){.id=ELEM_REC_UNREAD,.title=p->rec.podcast ? "Mark All Unplayed" : "Mark All Unread",
      .frame=box,.disabled=!enabled || p->count<=p->rec.unread_count});
    return;
  }
  const char *state=p->rec.podcast ? (p->rec.seen ? "Mark Unplayed" : "Mark Played") :
    (p->rec.seen ? "Mark unread" : "Mark read");
  rf_control(pass,(RFControl){.id=ELEM_REC_READ,.title=state,.frame=box,.disabled=!enabled});
}
static int rec_open(App *a,const char *id,const char *name,int article,int from_list)
{
  const Pane *source=a->pane;
  int podcast=source->rec.podcast;
  if (strlen(id)>64 || !go(a,depth_of(a,a->pane)+1)) return 0;
  Pane *p=a->pane;
  p->workspace=article ? REC_READER : REC_ITEMS;
  p->rec.podcast=podcast;
  p->rec.automatic=article && from_list && !podcast;
  if (article && from_list && podcast)
    sqlite3_snprintf(sizeof p->rec.playlist,p->rec.playlist,"%s",source->thread);
  strcpy(p->thread,id);
  sqlite3_snprintf(sizeof p->title,p->title,"%s",name);
  select_screen(a); rec_prepare(a); return 1;
}
/* An explicit activation may arrive before the resting repaint. If the
 * model changed, require the freshly authorized row at the same position
 * to still be the painted target; opening an unchanged row is deliberate. */
static int rec_authorize_row(App *a,Pane *p,int row,RFRecRow *target)
{
  if (!a->networked) return 1;
  if (a->sync.rec.state==RF_UNAUTHORIZED ||
      sqlite3_exec(a->store.db,"BEGIN",NULL,NULL,NULL)!=SQLITE_OK) return 0;
  RFRecView *v=&p->rec;
  RFRecSnapshot current;
  int allowed=rec_snapshot_read(&a->store,&current);
  if (allowed && !rec_same_page(&v->snapshot,&current,v->podcast,p->thread)) {
    RFRecRow confirmed={0};
    allowed=rec_collection_fetch(&a->store,&confirmed,1,p->thread,row,(RFRecSeek){0},v->podcast)==1 &&
      !strcmp(target->id,confirmed.id);
    if (allowed) *target=confirmed;
    v->valid=0;
    a->dirty=1;
  }
  if (rf_store_commit(&a->store)==SQLITE_OK) return allowed;
  rf_store_rollback(&a->store);
  return 0;
}

/* Label-based actions have no positional target to compare after a change.
 * Refresh the controls before accepting another tap on a changed view. */
static int rec_authorize_view(App *a,Pane *p)
{
  if (!a->networked) return 1;
  if (a->sync.rec.state==RF_UNAUTHORIZED || !sqlite3_get_autocommit(a->store.db)) return 0;
  RFRecSnapshot current;
  if (rec_snapshot_read(&a->store,&current) && rec_view_matches(p,&current)) return 1;
  p->rec.valid=0;
  a->dirty=1;
  return 0;
}

/* Clipboard and link dispatch can precede the next body-revision wake.
 * Catalog membership alone does not certify an already drawn revision. */
static int rec_authorize_document(App *a,Pane *p)
{
  RFRecView *v=&p->rec;
  char revision[RF_DOC_REV_SIZE];
  if (!a->networked) return 1;
  if (sqlite3_get_autocommit(a->store.db) &&
      rf_rec_doc_version(&a->store,p->thread,v->ref,revision)==v->doc_state &&
      !strcmp(revision,v->doc_revision) && rec_authorize_view(a,p)) return 1;
  v->valid=0;
  a->dirty=1;
  return 0;
}

#ifdef RF_HELM_MEDIA
static void rec_confirm_action(App *a,int id)
{
  Pane *p=a->pane;
  int choice=p->rec.confirm;
  p->rec.confirm=0;
  a->dirty=1;
  if (id!=ELEM_VIDEO_CONFIRM) return;
  if (p->workspace==REC_MEDIA) { storage_confirm(a,p,choice); return; }
  RFRecSnapshot current;
  const RFRecSnapshot *shown=&p->rec.confirmed;
  if (!rec_can_mark(a,p,1) || !rec_snapshot_read(&a->store,&current) ||
      !rec_same_catalog(shown,&current) || shown->news!=current.news || shown->podcast!=current.podcast) {
    p->notice="List changed · Check it and retry";
    rec_invalidate(a);
    return;
  }
  rec_mark(a,p,choice==ELEM_REC_READ,1);
}
#endif

static void rec_activate(App *a,int id)
{
  Pane *p=a->pane;
#ifdef RF_HELM_MEDIA
  if (p->workspace==REC_MEDIA) { media_activate(a,id); return; }
#endif
  if (a->networked && rec_page_motion(a)) return;
#ifdef RF_HELM_MEDIA
  if (p->rec.podcast && p->workspace==REC_READER && id>=ELEM_POD_PLAY && id<=ELEM_POD_DOWNLOAD) {
    if (!podcast_rejected(a) && rec_authorize_view(a,p)) podcast_notes_action(a,p,id);
    return;
  }
#endif
  RFRecView *v=&p->rec;
  if (id==ELEM_REC_READ || id==ELEM_REC_UNREAD) {
    int bulk=p->workspace==REC_ITEMS;
    if (!rec_can_mark(a,p,bulk) || !rec_authorize_view(a,p)) return;
    if (!bulk) rec_mark(a,p,!v->seen,0);
    else {
      int seen=id==ELEM_REC_READ;
      v->affected=seen ? v->unread_count : p->count-v->unread_count;
      if (v->affected<=0) return;
#ifdef RF_HELM_MEDIA
      v->confirmed=v->snapshot;
      v->confirm=id;
      a->dirty=1;
#else
      rec_mark(a,p,seen,1);
#endif
    }
    return;
  }
  const char *url=id==ELEM_REC_ORIGINAL && rec_authorize_view(a,p) ? v->url : NULL;
  int row=id-ELEM_ROWS;
  if (row>=0 && p->workspace!=REC_READER) {
    int i=row-v->first;
    if (i<0 || i>=v->n) return;
    RFRecRow target=v->rows[i];
    if (rec_authorize_row(a,p,row,&target))
      (void)rec_open(a,target.id,target.title,p->workspace==REC_ITEMS,1);
    return;
  }
  open_document_url(a,url);
}
// @relation(RF-SW-REC-011, RF-SW-HELM-POD-001, scope=range_end)
#endif
#endif
