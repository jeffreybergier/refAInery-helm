#ifndef RF_ROSTER_H
#define RF_ROSTER_H

/* Provider is presentation metadata, never part of an address or a draft key. */
static const char *service_badge(const RFThread *row, const char *filter)
{
  if (*filter || !*row->provider) return NULL;
  if (!SDL_strcasecmp(row->provider,"line")) return "LINE";
  if (!SDL_strcasecmp(row->provider,"imessage")) return "iMessage";
  if (!SDL_strcasecmp(row->provider,"sms")) return "SMS";
  if (!SDL_strcasecmp(row->provider,"matrix")) return "Matrix";
  return row->provider;
}

static const char *conversation_name(const RFThread *row, char *out)
{
  const char *label = service_badge(row, "");
  if (!label) return row->title;
  /* The Apple bridge also appends (iMessage) to SMS room titles. */
  size_t n = strlen(row->title);
  const size_t apple = sizeof " (iMessage)" - 1;
  if (!strcmp(label,"SMS") && n > apple && !SDL_strcasecmp(row->title+n-apple," (iMessage)"))
    label = "iMessage";
  char suffix[RF_SMALL_SIZE + 4];
  snprintf(suffix, sizeof suffix, " (%s)", label);
  size_t tail = strlen(suffix);
  if (n <= tail || SDL_strcasecmp(row->title + n - tail, suffix)) return row->title;
  memcpy(out, row->title, n - tail);
  out[n - tail] = 0;
  return out;
}

/* A wide parent follows its child by identity, never by a stale row index. */
static const Pane *cell_destination(const App *app, const Pane *parent)
{
  int next=depth_of(app,parent)+1;
  return app->multi && next<=app->leaf ? &app->panes[next] : NULL;
}

// @relation(RF-SW-HELM-025, scope=range_start, role=Implementation)
static const char *expiration_label(char label[40],int64_t deadline)
{
  time_t when=(time_t)deadline;
  struct tm local;
  if ((int64_t)when!=deadline || !localtime_r(&when,&local) ||
      !strftime(label,40,"Expiring %Y-%m-%d",&local)) return "Expiring";
  return label;
}

static const char *session_metadata(char out[RF_SMALL_SIZE+64],const RFUnit *u,RFCivil today)
{
  if (u->deadline) return expiration_label(out,u->deadline);
  char stamp[48]="",agent[RF_TITLE_SIZE]="";
  time_t when=(time_t)u->updated;
  struct tm local;
  if (u->updated>0 && localtime_r(&when,&local)) {
    RFCivil day={local.tm_year+1900,local.tm_mon+1,local.tm_mday};
    int age=rf_date_valid(day) && rf_date_valid(today) ? rf_date_distance(day,today) : -1;
    if (age==0 || age==1) strftime(stamp,sizeof stamp,age ? "Yesterday %H:%M" : "Today %H:%M",&local);
    else {
      char month[16];
      if (strftime(month,sizeof month,"%b",&local))
        snprintf(stamp,sizeof stamp,"%s %d, %04d %02d:%02d",month,day.day,day.year,local.tm_hour,local.tm_min);
    }
  }
  /* Before the root session exists, the request carries the agent name. */
  if (u->managed) {
    const char *name=u->has_session ? u->participant : u->agent;
    if (strcmp(name,"Pi")) floor_task_title(agent,name);
  }
  snprintf(out,RF_SMALL_SIZE+64,"%s%s%.*s",stamp,*stamp && *agent ? " · " : "",RF_SMALL_SIZE-1,agent);
  return out;
}

static int goal_actionable(const RFUnit *u)
{
  return u->managed && (*u->read_key || u->can_cancel);
}

static void session_status(char status[RF_SMALL_SIZE],const RFUnit *u)
{
  snprintf(status,RF_SMALL_SIZE,"%s",!u->managed ? "Pi" : *u->status ? u->status : "Managed");
  if (*status>='a' && *status<='z') *status+='A'-'a';
  for (char *p=status;*p;++p) if (*p=='_') *p=' ';
}

static void session_cell(App *app, SDL_Rect box, const RFUnit *u, const Pane *child, RFState state,int row)
{
  char meta[RF_SMALL_SIZE+64],status[RF_SMALL_SIZE];
  session_status(status,u);
  int alert=!strcmp(u->status,"blocked") || !strcmp(u->status,"failed") || !strcmp(u->status,"interrupted");
  rf_cell_draw(&app->ui,box,(RFCell){
    .style=RF_CELL_SUMMARY, .image=CELL_NONE, .title=u->title, .metadata=1,
    .subtitle=session_metadata(meta,u,rf_date_today()),
    .detail=status, .unread=u->unread,
    .status_id=app->networked && goal_actionable(u) ? ELEM_STATUS_BASE+row : 0,
    .pressed=app->pane->pressed,.hover=app->pane->hover,
    .detail_tone=alert ? CELL_ALERT : !strcmp(u->status,"running") ? CELL_SIGNAL : CELL_DEFAULT,
    .selected=child && !strcmp(child->group,u->key)
  },state);
}

// @relation(RF-SW-HELM-025, scope=range_end)
static void conversation_cell(App *app, SDL_Rect box, const RFThread *item, const Pane *list,
                              const Pane *child, RFState state)
{
  char name[RF_TITLE_SIZE],age[32]="",text[48];
  if (item->key.time) fmt_age(age,sizeof age,item->key.time);
  int agent=list->module==RF_FLOOR || !strcmp(item->kind,"agent") || !strcmp(item->kind,"bot");
  RFCell cell={.style=RF_CELL_SUMMARY, .image=agent ? CELL_AGENT : CELL_INITIALS,
    .title=conversation_name(item,name), .value=age, .detail=service_badge(item,list->service),
    .detail_tone=CELL_SIGNAL, .unread=item->unread,
    .subtitle=*item->preview ? item->preview : "No messages to display",
    .selected=child && !strcmp(child->thread,item->id)};
  if (app->networked && list->module==RF_MESS && item->outbox!=RF_ACCEPTED) {
    snprintf(text,sizeof text,"OUTBOX · %s",outbox_label(item->outbox));
    cell.subtitle=text;
    if (item->outbox==RF_FAILED) cell.subtitle_tone=CELL_ALERT;
  }
  rf_cell_draw(&app->ui,box,cell,state);
}
#endif
