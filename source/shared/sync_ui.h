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
  rf_label(&app->ui,name,x+27,y,79,1,RF_CAPTION);
  rf_label(&app->ui,state,x+108,y,75,1,RF_CAPTION);
  rf_label(&app->ui,age,x+width-86,y,86,1,RF_CAPTION);
}
#endif

static void sync_dialog(App *app, RFControls *pass)
{
  int w=app->multi ? (int)fmin(388,app->viewport_w-12) : app->viewport_w;
  int h=(int)fmin(396,app->height-10);
  int left=(app->viewport_w-w)/2, top=(app->height-h)/(app->multi ? 2 : 1), x=left+14, width=w-28;
  int disabled=0;
  const char *action="Sync Now";
#ifdef RF_NOC_CLIENT
  const RFSyncStatus *s=&app->sync;
  disabled=s->stopped || s->refreshing;
  if (s->stopped) action="Stopped";
  else if (s->refreshing) action="Refreshing…";
  else if (app->sync_level==RF_SYNC_STOP) action="Retry Now";
#endif
  if (pass->paint) {
    surface(app,(SDL_Rect){left,top,w,h},6,!app->multi);
    rf_label(&app->ui,"Sync Status",x,top+12,width,1,RF_NAV_TITLE);
#ifdef RF_NOC_CLIENT
    int step=(h-146)/8, y=top+79;
    sync_mark(app,app->sync_level,x+10,top+54);
    rf_label(&app->ui,sync_summary(s),x+27,top+45,width-27,2,RF_CAPTION);
    sync_row(app,"FLOOR",s->floor,x,y,width);
    sync_row(app,"MESS",s->mess,x,y+step,width);
    sync_row(app,"Mail",s->mail,x,y+2*step,width);
    if (!s->rec_absent) sync_row(app,"REC",s->rec,x,y+3*step,width);
    if (s->selected) sync_row(app,"History",s->history,x,y+4*step,width);
    char counts[112];
    snprintf(counts,sizeof counts,"Outbox: %d queued · %d uncertain · %d failed",s->queued,s->unknown,s->failed);
    rf_label(&app->ui,s->counts_missing || s->stopped ? "Outbox unavailable" : counts,x,y+5*step,width,2,RF_CAPTION);
    rf_label(&app->ui,app->writable ? "Read & write · Local cache" : "Read only · Local cache",x,y+7*step,width,1,RF_CAPTION);
#endif
  }
  rf_header_action(pass,ELEM_SYNC_CLOSE,(SDL_Rect){left+w-80,top+4,72,44},"Done",0);
#ifdef RF_IOS_ACCOUNT
  int half=(width-8)/2;
  rf_control(pass,(RFControl){.id=ELEM_ACCOUNT,.title="Account",
    .frame={x,top+h-52,half,44}});
  x+=half+8;
  width-=half+8;
#endif
  rf_control(pass,(RFControl){.id=ELEM_SYNC_NOW,.title=action,.disabled=disabled,
    .frame={x,top+h-52,width,44}});
}
