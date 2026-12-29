/* Theme and sync share the rightmost visible header, even when the strip
 * has been scrolled away from the leaf. Previews still have a theme switch. */
static int global_header(const App *app)
{
  if (!app->multi) return 1;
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
  if (s->counts_missing) return "Outbox status unavailable";
  if (s->failed || s->unknown) return "Check outgoing operations";
  if (s->floor.state==RF_CONNECTING || s->mess.state==RF_CONNECTING) return "Connecting to NOC…";
  if (s->selected && s->history.state==RF_CONNECTING) return "Refreshing history…";
  if (s->mail.state==RF_CONNECTING) return "Checking mail…";
  if (s->refreshing) return "Refreshing…";
  if (s->backfilling && s->hydrating) return "Syncing history and mail…";
  if (s->backfilling) return "Syncing history…";
  if (s->hydrating) return "Syncing mail…";
  return "Up to date";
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
  lines=5+!s->rec_absent+!!s->selected;
#ifdef RF_HELM_MEDIA
  int youtube=app->media_store || app->media_worker;
  MediaSyncInfo *info=&app->youtube_sync;
  if (youtube && !info->state) *info=media_sync_info(app);
  const struct { const char *label, *value; } details[]={
    {"YouTube",info->state}, {NULL,info->reason}, {"Last success",info->last},
    {"Next eligible",info->next}, {NULL,app->youtube_notice}
  };
  if (youtube) {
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
  int fixed=48+44*buttons, gaps=1+2*buttons;
  int gap=(int)fmin(12,fmax(0,(app->height-fixed-17*lines)/gaps));
  int step=lines ? (int)fmin(28,fmax(15,(app->height-fixed-gap*gaps)/lines)) : 0;
  int h=fixed+step*lines+gap*gaps;
  int left=(app->viewport_w-w)/2, top=(app->height-h)/(app->multi ? 2 : 1), x=left+14, width=w-28;
  if (pass->paint) {
    surface(app,(SDL_Rect){left,top,w,h},6,!app->multi);
    rf_label(&app->ui,"Sync Status",x,top+12,width-76,1,RF_NAV_TITLE);
#ifdef RF_NOC_CLIENT
    int y=top+48+(step-18)/2;
    sync_mark(app,app->sync_level,x+10,y+9);
    rf_label(&app->ui,sync_summary(s),x+27,y,width-27,1,RF_CAPTION);
    y+=step+gap;
    rf_fill(app->renderer,(SDL_Rect){x,y-gap/2-(step-18)/2,width,1},app->theme->edge);
    sync_row(app,"FLOOR",s->floor,x,y,width); y+=step;
    sync_row(app,"MESS",s->mess,x,y,width); y+=step;
    sync_row(app,"Mail",s->mail,x,y,width); y+=step;
    if (!s->rec_absent) { sync_row(app,"REC",s->rec,x,y,width); y+=step; }
    if (s->selected) { sync_row(app,"History",s->history,x,y,width); y+=step; }
    char counts[112];
    snprintf(counts,sizeof counts,"Outbox: %d queued · %d uncertain · %d failed",s->queued,s->unknown,s->failed);
    rf_label(&app->ui,s->counts_missing || s->stopped ? "Outbox unavailable" : counts,x,y,width,1,RF_CAPTION);
#endif
  }
  rf_header_action(pass,ELEM_SYNC_CLOSE,(SDL_Rect){left+w-80,top+4,72,44},"Done",0);
  int bottom=top+h-gap;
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
      if (label) {
        rf_label(&app->ui,label,x,y+(step-18)/2,104,1,i ? RF_CAPTION : RF_CAPTION_ALERT);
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
}
