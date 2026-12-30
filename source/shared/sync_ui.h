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
  if (s->failed || s->unknown) return "Check outgoing operations";
  if (s->floor.state==RF_CONNECTING || s->mess.state==RF_CONNECTING) return "Connecting to NOC…";
  if (s->selected && s->history.state==RF_CONNECTING) return "Refreshing history…";
  if (s->mail.state==RF_CONNECTING) return "Checking mail…";
  if (!s->rec_absent && s->rec.state==RF_CONNECTING) return "Syncing REC…";
  if (s->bunk_eligible && !s->bunk_disabled && s->bunk.state==RF_CONNECTING) return "Syncing BUNK…";
  if (s->refreshing) return "Refreshing…";
  if (s->queued) return "Outgoing operations queued";
  if (s->rec_hydrating) return "Syncing REC articles…";
  if (s->backfilling && s->hydrating) return "Syncing history and mail…";
  if (s->backfilling) return "Syncing history…";
  if (s->hydrating) return "Syncing mail…";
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

/* Use the same snapshot for the header and the dialog. The provider state
 * describes REC's last YouTube poll, not this client's catalog download. */
static SyncHealth sync_health(App *app)
{
  SyncHealth h={.level=rf_sync_level(&app->sync),.summary=sync_summary(&app->sync)};
#ifdef RF_HELM_MEDIA
  h.media=app->media_worker || app->media_store || (app->networked && !app->sync.rec_absent);
  RFMediaWorkerStatus *m=&app->media_status;
  /* A 404 from both optional endpoints means no REC module. A working
   * feed endpoint must never mask a missing media endpoint (or vice versa). */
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
    app->youtube_sync.level==RF_SYNC_BUSY ? "Refreshing YouTube…" : "Check YouTube sync");
#endif
  return h;
}

static void sync_detail(App *app,const char *name,const char *value,RFSyncLevel level,int x,int y,int width)
{
  sync_mark(app,level,x+10,y+9);
  rf_label(&app->ui,name,x+27,y,80,1,RF_CAPTION);
  rf_right_label(&app->ui,(SDL_Rect){x+107,y,width-107,18},value,12,app->theme->ink);
}

static void sync_row(App *app, const char *name, RFSyncRow row, int x, int y, int width)
{
  char age[48];
  long seconds=(long)difftime(time(NULL),(time_t)row.success);
  if (!row.success) snprintf(age,sizeof age,"No sync yet");
  else if (seconds<5) snprintf(age,sizeof age,"Just now");
  else snprintf(age,sizeof age,"%ld%s ago",seconds<60 ? seconds : seconds<3600 ? seconds/60 :
                seconds<86400 ? seconds/3600 : seconds/86400,
                seconds<60 ? "s" : seconds<3600 ? "m" : seconds<86400 ? "h" : "d");
  const char *state=row.state==RF_UNAUTHORIZED ? "Denied" : row.state==RF_OFFLINE ? "Offline" :
    row.state==RF_STALE ? "Stale" : row.state==RF_CONNECTING ? "Checking" : "Current";
  sync_mark(app,row.state<=RF_OFFLINE ? RF_SYNC_STOP : row.state<0 ? RF_SYNC_WARN :
            row.state==RF_CONNECTING ? RF_SYNC_BUSY : RF_SYNC_OK,x+10,y+9);
  int column=(width-27)/3;
  rf_label(&app->ui,name,x+27,y,column,1,RF_CAPTION);
  rf_label(&app->ui,state,x+27+column,y,column,1,RF_CAPTION);
  rf_right_label(&app->ui,(SDL_Rect){x+width-column,y,column,18},age,12,app->theme->dim);
}
#endif

static void sync_dialog(App *app, RFControls *pass)
{
  int w=app->multi ? (int)fmin(388,app->viewport_w-12) : app->viewport_w;
  int lines=0, buttons=1;
  int disabled=0;
  const char *action="Sync Now";
#ifdef RF_NOC_CLIENT
  const RFSyncStatus *s=&app->sync;
  /* Summary, FLOOR, MESS, Mail, optional services, outbox. */
  SyncHealth health=sync_health(app);
  lines=6+!!s->selected+!!s->bunk_eligible+!!s->backfilling;
#ifdef RF_HELM_MEDIA
  int youtube=health.media;
  MediaSyncInfo *info=&app->youtube_sync;
  char work[100];
  const RFMediaWorkerStatus *m=&app->media_status;
  snprintf(work,sizeof work,"Media: %d pending · %d paused · %d failed",m->queued,m->paused,m->failed);
  const struct { const char *label, *value; } details[]={
    {health.catalog==RF_SYNC_OK ? "YouTube" : "YT (cached)",info->state}, {NULL,info->reason}, {"Last success",info->last},
    {"Next eligible",info->next}, {NULL,app->youtube_notice}
  };
  int jobs=m->queued || m->paused || m->failed;
  const RFArtworkCounts *a=&m->artwork;
  int show_art=m->access==RF_ACCESS_CONFIRMED && (m->artwork_error || a->cached || a->pending || a->deferred);
  if (youtube) {
    lines+=2+jobs+show_art;
    for (size_t i=0;i<SDL_arraysize(details);i++)
      if (details[i].value && *details[i].value) lines++;
    buttons++;
  }
#endif
  disabled=s->stopped || s->refreshing;
  if (s->stopped) action="Stopped";
  else if (s->refreshing) action="Refreshing…";
  else if (app->sync_level==RF_SYNC_STOP) action="Retry Now";
#endif
  /* Keep full tap targets. Compress section gaps before text on short screens. */
  int fixed=NAV_BAR_H+4+44*buttons, gaps=1+2*buttons;
  int gap=(int)fmin(12,fmax(0,(app->height-fixed-17*lines)/gaps));
  int step=lines ? (int)fmin(28,fmax(15,(app->height-fixed-gap*gaps)/lines)) : 0;
  int h=fixed+step*lines+gap*gaps;
  app->sync_overflow=SDL_max(0,h-app->height);
  int shift=app->overlay.touch.shift;
  if (!app->overlay.touch.down && !app->overlay.touch.view.fling)
    shift=SDL_max(0,SDL_min(app->sync_overflow,shift));
  int top=SDL_max(0,(app->height-h)/(app->multi ? 2 : 1));
  int left=(app->viewport_w-w)/2, x=left+14, width=w-28;
  SDL_Rect frame={left,top,w,SDL_min(app->height,h)};
  if (pass->paint) surface(app,frame,6,!app->multi);
  if (!modal_body_begin(app,pass,frame,"Sync Status",ELEM_SYNC_CLOSE,0,0)) return;
  int content=top-shift;
  if (pass->paint) {
#ifdef RF_NOC_CLIENT
    int y=content+NAV_BAR_H+4+(step-18)/2;
    sync_mark(app,health.level,x+10,y+9);
    rf_label(&app->ui,health.summary,x+27,y,width-27,1,RF_CAPTION);
    y+=step+gap;
    rf_fill(app->renderer,(SDL_Rect){x,y-gap/2-(step-18)/2,width,1},app->theme->edge);
    sync_row(app,"FLOOR",s->floor,x,y,width); y+=step;
    sync_row(app,"MESS",s->mess,x,y,width); y+=step;
    RFSyncRow mail=s->mail, feeds=s->rec;
    if (s->hydrating && mail.state==RF_CURRENT) mail.state=RF_CONNECTING;
    if (s->rec_hydrating && feeds.state==RF_CURRENT) feeds.state=RF_CONNECTING;
    sync_row(app,"Mail",mail,x,y,width); y+=step;
    if (s->rec_absent) rf_label(&app->ui,"REC feeds: not configured",x+27,y,width-27,1,RF_CAPTION);
    else sync_row(app,"REC feeds",feeds,x,y,width);
    y+=step;
    if (s->bunk_eligible) {
      if (s->bunk_disabled) rf_label(&app->ui,"BUNK: disabled",x+27,y,width-27,1,RF_CAPTION);
      else sync_row(app,"BUNK",s->bunk,x,y,width);
      y+=step;
    }
    if (s->selected) { sync_row(app,"History",s->history,x,y,width); y+=step; }
    if (s->backfilling) { sync_detail(app,"Backfill","Syncing history…",RF_SYNC_BUSY,x,y,width); y+=step; }
    char counts[112];
    snprintf(counts,sizeof counts,"Outbox: %d queued · %d uncertain · %d failed",s->queued,s->unknown,s->failed);
    rf_label(&app->ui,s->counts_missing || s->stopped ? "Outbox unavailable" : counts,x,y,width,1,RF_CAPTION);
#ifdef RF_HELM_MEDIA
    if (youtube) {
      y+=step;
      if (health.catalog==RF_SYNC_OK) sync_row(app,"Catalog",(RFSyncRow){RF_CURRENT,m->catalog_success},x,y,width);
      else sync_detail(app,"Catalog",health.catalog_text,health.catalog,x,y,width);
      y+=step;
      sync_detail(app,"Device",health.device_text,health.device,x,y,width);
      if (jobs) { y+=step; rf_label(&app->ui,work,x,y,width,1,RF_CAPTION); }
      if (show_art) {
        char progress[80];
        if (m->artwork_error) snprintf(progress,sizeof progress,"Unavailable");
        else if (a->deferred) snprintf(progress,sizeof progress,"%d/%d · %d retrying",a->cached,
          a->cached+a->pending+a->deferred,a->deferred);
        else if (a->pending) snprintf(progress,sizeof progress,"Caching %d / %d",a->cached,a->cached+a->pending);
        else snprintf(progress,sizeof progress,"%d cached",a->cached);
        sync_detail(app,"Artwork",progress,health.artwork,x,y+step,width);
      }
    }
#endif
#endif
  }
  int bottom=content+h-gap;
#ifdef RF_HELM_MEDIA
  if (youtube) {
    int y=bottom-44;
    rf_control(pass,(RFControl){.id=ELEM_SYNC_YOUTUBE,.frame={x,y,width,44},
      .title=app->youtube_ticket ? "Queuing refresh…" : "Refresh YouTube on REC",
      .disabled=!app->media_worker || app->media_closing || app->media_ticket ||
        !rf_media_accepts(app->media_status.access,RF_MEDIA_REFRESH)});
    y-=gap;
    for (int i=(int)SDL_arraysize(details)-1;i>=0;i--) {
      const char *label=details[i].label, *value=details[i].value;
      if (!value || !*value) continue;
      y-=step;
      if (!pass->paint) continue;
      if (!i) sync_detail(app,label,value,health.catalog==RF_SYNC_OK ? info->level : health.catalog,
                          x,y+(step-18)/2,width);
      else if (label) {
        rf_label(&app->ui,label,x,y+(step-18)/2,104,1,RF_CAPTION);
        rf_right_label(&app->ui,(SDL_Rect){x+104,y,width-104,step},value,12,app->theme->ink);
      } else rf_label(&app->ui,value,x,y+(step-18)/2,width,1,RF_CAPTION);
    }
    bottom=y-gap;
  }
#endif
#ifdef RF_IOS_ACCOUNT
  int half=(width-8)/2;
  rf_control(pass,(RFControl){.id=ELEM_ACCOUNT,.title="Account",
    .frame={x,bottom-44,half,44}});
  x+=half+8;
  width-=half+8;
#endif
  rf_control(pass,(RFControl){.id=ELEM_SYNC_NOW,.title=action,.disabled=disabled,
    .frame={x,bottom-44,width,44}});
  body_end(app,pass);
}
