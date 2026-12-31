/* Theme and sync share the rightmost visible header, even when the strip
 * has been scrolled away from the leaf. Previews still have a theme switch. */
static int global_header(const App *app)
{
  if (!app->multi) return 1;
  /* Keep the controls attached to the arriving pane through the rebound. */
  if (app->entering && app->dir>0) return app->pane==&app->panes[app->leaf];
  for (int i=app->leaf;i>=HOME;--i) {
    int right=pane_x(app,i)+app->width;
    if (right<=app->viewport_w && right>=146) return app->pane==&app->panes[i];
  }
  return 0;
}

static void sync_mark(App *app, int level, int x, int y)
{
  /* RFSyncLevel order. Both healthy states share the same green. */
  static const RFIcon icons[]={RF_ICON_HALO,RF_ICON_SYNC,RF_ICON_WARNING,RF_ICON_STOP};
  static const SDL_Color dark[]={{56,214,137,255},{255,209,63,255},{255,89,85,255}};
  static const SDL_Color light[]={{0,139,76,255},{204,145,0,255},{199,39,47,255}};
  int color=level>0 ? level-1 : 0;
  rf_icon(&app->ui,icons[level],x,y,(app->theme==&rf_cleanroom ? light : dark)[color]);
}

#ifdef RF_NOC_CLIENT
static const char *sync_summary(const RFSyncStatus *s)
{
  if (s->stopped) return "Sync stopped · reopen refAInery";
  if (rf_sync_level(s)==RF_SYNC_STOP)
    return s->floor.state==RF_UNAUTHORIZED || s->mess.state==RF_UNAUTHORIZED ?
      "Access denied · check NOC credentials" : "Offline · showing cached data";
  if (s->floor.state<0 || s->mess.state<0) return "Some lists may be out of date";
  if (s->selected && s->history.state<0) return "History may be out of date";
  if (s->mail.state<0) return "Mail sync paused";
  if (s->rec.state<0) return "REC sync paused";
  if (s->bunk_eligible && !s->bunk_disabled && s->bunk.state<0) return "BUNK sync paused";
  if (s->counts_missing) return "Outbox status unavailable";
  if (s->failed || s->unknown) return "Check the outbox";
  if (s->floor.state==RF_CONNECTING || s->mess.state==RF_CONNECTING) return "Connecting to NOC…";
  if (s->selected && s->history.state==RF_CONNECTING) return "Loading history…";
  if (s->mail.state==RF_CONNECTING) return "Checking mail…";
  if (!s->rec_absent && s->rec.state==RF_CONNECTING) return "Syncing REC…";
  if (s->bunk_eligible && !s->bunk_disabled && s->bunk.state==RF_CONNECTING) return "Syncing BUNK…";
  if (s->refreshing) return "Checking for changes…";
  if (s->queued) return "Outbox items queued";
  if (s->chat.photos.pending) return "Saving recent photos…";
  if (s->rec_hydrating) return "Saving articles…";
  if (s->backfilling && s->hydrating) return "Saving history and mail…";
  if (s->backfilling) return "Saving history…";
  if (s->hydrating) return "Saving mail…";
  if (s->chat.received.pending) return "Saving chat artwork…";
  if (s->chat.packs.pending) return "Saving LINE packs…";
  return "Up to date";
}

typedef struct {
  RFSyncLevel level;
  const char *summary;
#ifdef RF_HELM_MEDIA
  int media;
  RFSyncLevel catalog, device, artwork;
  const char *catalog_text, *device_text;
#endif
} SyncHealth;

#ifdef RF_HELM_MEDIA
static void sync_include(SyncHealth *h,RFSyncLevel level,const char *summary)
{
  if (level>h->level) { h->level=level; h->summary=summary; }
}
#endif

/* The header and sheet have one severity. A successful catalog pull says
 * nothing about when REC last reached the provider. */
static SyncHealth sync_health(App *app)
{
  SyncHealth h={.level=rf_sync_level(&app->sync),.summary=sync_summary(&app->sync)};
#ifdef RF_HELM_MEDIA
  h.media=app->media_worker || app->media_store || (app->networked && !app->sync.rec_absent);
  RFMediaWorkerStatus *m=&app->media_status;
  if (app->sync.rec_absent && m->catalog_ready && m->error==RF_MEDIA_MISSING &&
      !m->catalog_success && !m->queued && !m->failed && !m->device_error) h.media=0;
  if (!h.media) return h;
  const char *storage=media_storage_error(app);
  if (storage) { h.catalog=RF_SYNC_WARN; h.catalog_text=storage; }
  else if (m->access==RF_ACCESS_REJECTED) { h.catalog=RF_SYNC_WARN; h.catalog_text="Media access denied"; }
  else if (m->connection==RF_MEDIA_CONNECTING || app->media_open_error==RF_MEDIA_BUSY) {
    h.catalog=RF_SYNC_BUSY; h.catalog_text="Checking media…";
  } else if (m->connection!=RF_MEDIA_CURRENT || !app->media_store) {
    h.catalog=RF_SYNC_WARN; h.catalog_text=media_connection(app);
  } else h.catalog_text="Current";
  sync_include(&h,h.catalog,h.catalog_text);
  if (storage || m->device_error<0) { h.device=RF_SYNC_WARN; h.device_text="Device index unavailable"; }
  else if (!m->device_ready) { h.device=RF_SYNC_BUSY; h.device_text="Checking device…"; }
  else if (m->failed) { h.device=RF_SYNC_WARN; h.device_text="Device download failed"; }
  else if (m->error<0 && m->error!=RF_MEDIA_BUSY && h.catalog==RF_SYNC_OK) {
    h.device=RF_SYNC_WARN; h.device_text=media_error(m->error);
  } else if (m->queued || app->media_ticket) { h.device=RF_SYNC_BUSY; h.device_text="Media work queued"; }
  else h.device_text="Ready";
  sync_include(&h,h.device,h.device_text);
  if (m->access==RF_ACCESS_CONFIRMED) {
    h.artwork=m->artwork_error || m->artwork.deferred ? RF_SYNC_WARN :
      m->artwork.pending ? RF_SYNC_BUSY : RF_SYNC_OK;
    sync_include(&h,h.artwork,m->artwork_error ? "Artwork status unavailable" :
      m->artwork.deferred ? "Artwork retries pending" : "Caching artwork…");
  }
  if (!app->youtube_sync.state) app->youtube_sync=media_sync_info(app);
  if (h.catalog==RF_SYNC_OK) sync_include(&h,app->youtube_sync.level,
    app->youtube_sync.level==RF_SYNC_BUSY ? "REC is checking YouTube…" : "Check YouTube sync");
#endif
  return h;
}

/* Only deliberate disclosure changes the scroll range. The shell fits the
 * collapsed report. All live strings have a single, fixed-height slot. */
enum { SYNC_INTRO=60, SYNC_GROUP=30, SYNC_ROW=27, SYNC_LINK=44 };
static unsigned sync_bit(int id) { return 1u<<(id-ELEM_SYNC_CONTENT); }
static int sync_extra(int id)
{
  switch (id) {
    case ELEM_SYNC_DOWNLOADS: return 7*SYNC_ROW;
    case ELEM_SYNC_PROVIDER: return 5*SYNC_ROW;
    default: return 3*SYNC_ROW;
  }
}

static void sync_toggle(App *app,int id,SDL_Rect row)
{
  app->sync_details^=sync_bit(id);
  RFTouch *t=&app->overlay.touch;
  int extra=sync_extra(id);
  if (app->sync_details&sync_bit(id)) {
    int bottom=app->sync_frame.y+app->sync_frame.h;
    int reveal=SDL_min(row.y-app->sync_frame.y-NAV_BAR_H,row.y+row.h+extra-bottom);
    t->shift+=SDL_max(0,reveal);
  } else t->shift=SDL_min(t->shift,SDL_max(0,app->sync_overflow-extra));
  t->view.pos=t->shift;
}

typedef struct { App *app; RFControls *pass; int x,y,w; } SyncReport;

static void sync_group(SyncReport *r,const char *title)
{
  if (r->pass->paint) {
    rf_fill(r->app->renderer,(SDL_Rect){r->x,r->y,r->w,1},r->app->theme->edge);
    rf_label(&r->app->ui,title,r->x,r->y+7,r->w,1,RF_SIGNAL);
  }
  r->y+=SYNC_GROUP;
}

/* Leave the same trailing gutter on every check, with or without a disclosure. */
static void sync_columns(SyncReport *r,int height,const char *name,const char *state,int warning,int64_t success)
{
  RFUIContext *ui=&r->app->ui;
  int label=r->w-164,mid=r->y+height/2;
  rf_label(ui,name,r->x,mid-10,label,1,RF_NOTE);
  rf_label(ui,state,r->x+label,mid-9,success<0 ? 138 : 80,1,warning ? RF_ACCENT : RF_DETAIL);
  if (success>=0) {
    char stamp[32]="—";
    fmt_age(stamp,sizeof stamp,success);
    rf_right_label(ui,(SDL_Rect){r->x+r->w-84,r->y,60,height},stamp,13,ui->theme->dim);
  }
}

static void sync_check(SyncReport *r,const char *name,RFSyncRow row,const char *inactive)
{
  const char *state=row.state==RF_UNAUTHORIZED ? "Denied" : row.state==RF_OFFLINE ? "Offline" :
    row.state==RF_STALE ? "Stale" : row.state==RF_CONNECTING ? "Checking" : "Current";
  if (r->pass->paint) sync_columns(r,SYNC_ROW,name,inactive ? inactive : state,
                                   !inactive && row.state<0,inactive ? -1 : row.success);
  r->y+=SYNC_ROW;
}

/* Shared hit and paint geometry. A disclosure is never a network action. */
static int sync_link(SyncReport *r,int id,const char *name,const char *value,int warning)
{
  int open=!!(r->app->sync_details&sync_bit(id));
  SDL_Rect row={r->x,r->y,r->w,SYNC_LINK};
  RFState state=rf_control(r->pass,(RFControl){.id=id,.frame=row,.title=name,.style=RF_CUSTOM});
  if (r->pass->paint) {
    RFUIContext *ui=&r->app->ui;
    if (state==RF_STATE_PRESSED) rf_fill(r->app->renderer,row,ui->theme->edge);
#ifdef RF_HELM_MEDIA
    if (id==ELEM_SYNC_PROVIDER) sync_columns(r,SYNC_LINK,name,value,warning,r->app->media_status.catalog_success);
    else
#endif
    {
      rf_label(ui,name,r->x,r->y+11,124,1,RF_NOTE);
      rf_right_label(ui,(SDL_Rect){r->x+124,r->y,r->w-150,SYNC_LINK},value,13,
                     warning ? ui->theme->brass : ui->theme->dim);
    }
    rf_icon(ui,open ? RF_ICON_DOWN : RF_ICON_NEXT,r->x+r->w-10,r->y+22,ui->theme->brass);
  }
  r->y+=SYNC_LINK;
  return open;
}

static void sync_value(SyncReport *r,const char *name,const char *value)
{
  if (r->pass->paint) {
    int label=*name ? 106 : 0;
    if (label) rf_label(&r->app->ui,name,r->x+8,r->y+4,label-8,1,RF_CAPTION);
    rf_right_label(&r->app->ui,(SDL_Rect){r->x+label,r->y,r->w-label,SYNC_ROW},
                   value && *value ? value : "—",12,r->app->theme->ink);
  }
  r->y+=SYNC_ROW;
}

static void sync_count(SyncReport *r,const char *name,int n,int unavailable)
{
  char text[24];
  snprintf(text,sizeof text,"%d",n);
  sync_value(r,name,unavailable ? "Unavailable" : text);
}

static void sync_downloads(SyncReport *r,const char *name,RFArtworkCounts a,int missing)
{
  char text[64];
  int total=a.cached+a.pending+a.deferred+a.unavailable;
  if (a.deferred) snprintf(text,sizeof text,"%d / %d · %d retrying",a.cached,total,a.deferred);
  else snprintf(text,sizeof text,"%d / %d",a.cached,total);
  sync_value(r,name,missing ? "Unavailable" : text);
  if (!missing && a.unavailable) sync_count(r,"Unavailable",a.unavailable,0);
}

static void sync_report(SyncReport *r)
{
  App *app=r->app;
  const RFSyncStatus *s=&app->sync;
  SyncHealth h=sync_health(app);
  if (r->pass->paint) {
    sync_mark(app,h.level,r->x+11,r->y+17);
    rf_label(&app->ui,h.summary,r->x+30,r->y+6,r->w-30,1,RF_DETAIL_TITLE);
    rf_label(&app->ui,"Automatic sync · Last success on this device",r->x,r->y+33,r->w,1,RF_CAPTION);
  }
  r->y+=SYNC_INTRO;
  int goal=app->pane->module==RF_FLOOR;
  sync_group(r,"FLOOR");
  sync_check(r,"Goals",s->floor,NULL);
  if (s->selected && goal) sync_check(r,"Open transcript",s->history,NULL);
  sync_group(r,"MESS");
  sync_check(r,"Conversations",s->mess,NULL);
  if (s->selected && !goal) sync_check(r,"Open chat",s->history,NULL);
  sync_check(r,"Mail",s->mail,NULL);
  if (s->bunk_eligible) {
    sync_group(r,"BUNK");
    sync_check(r,"Calendar",s->bunk,s->bunk_disabled ? "Disabled" : NULL);
  }
  sync_group(r,"REC");
  sync_check(r,"News & Podcasts",s->rec,s->rec_absent ? "Not configured" : NULL);
#ifdef RF_HELM_MEDIA
  const RFMediaWorkerStatus *m=&app->media_status;
  const MediaSyncInfo *info=&app->youtube_sync;
  const char *status=!h.media ? "Not set up" : h.catalog==RF_SYNC_WARN ? "Unavailable" :
    h.catalog==RF_SYNC_BUSY ? "Checking" : info->level==RF_SYNC_WARN ? "REC issue" :
    info->level==RF_SYNC_BUSY ? "Updating" : "Current";
  if (sync_link(r,ELEM_SYNC_PROVIDER,"YouTube",status,h.catalog==RF_SYNC_WARN || (h.media && info->level==RF_SYNC_WARN))) {
    int cached=h.catalog!=RF_SYNC_OK;
    sync_value(r,"Catalog",h.media ? h.catalog_text : "Not configured");
    sync_value(r,cached ? "REC (cached)" : "On REC",h.media ? info->state : NULL);
    sync_value(r,"Last success",h.media ? info->last : NULL);
    sync_value(r,"Next eligible",h.media ? info->next : NULL);
    sync_value(r,"Last error",h.media && info->reason ? info->reason : "—");
  }
#endif
  sync_group(r,"ON THIS DEVICE");
  const char *activity=s->backfilling || s->hydrating || s->rec_hydrating || rf_chat_downloading(s) ? "Saving…" : "Idle";
  if (sync_link(r,ELEM_SYNC_CONTENT,"Offline content",s->stopped ? "Stopped" : activity,0)) {
    sync_downloads(r,"Recent photos",s->chat.photos,s->chat_counts_missing);
    sync_downloads(r,"Chat artwork",s->chat.received,s->chat_counts_missing);
    sync_downloads(r,"LINE pack art",s->chat.packs,s->chat_counts_missing);
    sync_value(r,"History",s->backfilling ? "Saving" : "Idle");
    sync_value(r,"Mail bodies",s->hydrating ? "Saving" : "Idle");
    sync_value(r,"Articles",s->rec_absent ? "Not configured" : s->rec_hydrating ? "Saving" : "Idle");
  }
#ifdef RF_HELM_MEDIA
  const RFArtworkCounts *a=&m->artwork;
  int warning=h.device==RF_SYNC_WARN || h.artwork==RF_SYNC_WARN;
  const char *work=!h.media ? "Not configured" : warning ? "Needs attention" :
    h.device==RF_SYNC_BUSY ? "Working…" : h.artwork==RF_SYNC_BUSY ? "Saving artwork" : m->paused ? "Paused" : "Idle";
  if (sync_link(r,ELEM_SYNC_DOWNLOADS,"Downloads",work,warning)) {
    int missing=!h.media || m->access!=RF_ACCESS_CONFIRMED || m->artwork_error;
    sync_value(r,"Device index",h.media ? h.device_text : "Not configured");
    sync_count(r,"Queued",m->queued,!m->device_ready);
    sync_count(r,"Paused",m->paused,!m->device_ready);
    sync_count(r,"Failed",m->failed,!m->device_ready);
    sync_count(r,"Art cached",a->cached,missing);
    sync_count(r,"Art pending",a->pending,missing);
    sync_count(r,"Art retrying",a->deferred,missing);
  }
#endif
  int missing=s->counts_missing || s->stopped;
  const char *outbox=missing ? "Unavailable" : s->failed || s->unknown ? "Needs attention" : s->queued ? "Queued" : "Empty";
  if (sync_link(r,ELEM_SYNC_OUTBOX,"Outbox",outbox,missing || s->failed || s->unknown)) {
    sync_count(r,"Queued",s->queued,missing);
    sync_count(r,"Uncertain",s->unknown,missing);
    sync_count(r,"Failed",s->failed,missing);
  }
}
#endif

static void sync_dialog(App *app, RFControls *pass)
{
  int w=app->multi ? (int)fmin(388,app->viewport_w-12) : app->viewport_w;
  int h=NAV_BAR_H+8,extra=0;
#ifdef RF_NOC_CLIENT
  int bunk=!!app->sync.bunk_eligible;
  h+=SYNC_INTRO+(4+bunk)*SYNC_GROUP+(4+bunk+!!app->sync.selected)*SYNC_ROW+2*SYNC_LINK;
#ifdef RF_HELM_MEDIA
  h+=2*SYNC_LINK;
#endif
  for (int id=ELEM_SYNC_CONTENT;id<=ELEM_SYNC_PROVIDER;id++)
    if (app->sync_details&sync_bit(id)) extra+=sync_extra(id);
#else
  h+=120;
#endif
#ifdef RF_IOS_ACCOUNT
  h+=44;
#endif
  app->sync_overflow=SDL_max(0,h-app->height)+extra;
  int top=SDL_max(0,(app->height-h)/(app->multi ? 2 : 1));
  int left=(app->viewport_w-w)/2;
  SDL_Rect frame={left,top,w,SDL_min(app->height,h)};
  if (pass->paint) surface(app,frame,6,!app->multi);
  if (!modal_body_begin(app,pass,frame,"Sync Status",ELEM_SYNC_CLOSE,0,0)) return;
#ifdef RF_NOC_CLIENT
  app->sync_frame=frame;
  int shift=app->overlay.touch.shift;
  if (!app->overlay.touch.down && !app->overlay.touch.view.fling)
    shift=SDL_max(0,SDL_min(app->sync_overflow,shift));
  SyncReport report={app,pass,left+14,top+NAV_BAR_H-shift,w-28};
  sync_report(&report);
#ifdef RF_IOS_ACCOUNT
  rf_control(pass,(RFControl){.id=ELEM_ACCOUNT,.title="Account",.frame={report.x,report.y,report.w,44}});
#endif
#endif
  body_end(app,pass);
}
