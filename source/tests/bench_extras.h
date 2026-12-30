/* Supplemental HELMbench only. Checks inspect the live projection and clipped
 * controls after a present; all navigation is through the shared touch driver. */
#include "bench_photo.h"

#define EXTRA_CHILD_NOTE "Ridge samples reconciled by the review worker."
#define EXTRA_MAIL_HEAD "Archive follow-up"
#define EXTRA_MAIL_SUBJECT "Synthetic reply: Ridge survey"
#define EXTRA_JOB "request-bench-0383"
#define EXTRA_JOB_TITLE "Queued ridge calibration"
#define EXTRA_RUN "bench-run-0382"
#define EXTRA_RUN_SESSION "bench-root-0382"
#define EXTRA_RUN_TITLE "Run-only calibration"
#define EXTRA_RUN_NOTE "Calibration completed at the north ridge."
#define EXTRA_ARCHIVE_FEED "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define EXTRA_ARCHIVE_TITLE "Archived dispatch: Instrument setup"
enum { EXTRA_COMBINED_ROW=1, EXTRA_RUN_ROW=2, EXTRA_JOB_ROW=3 };

static int bench_extras_seed(RFStore *store)
{
  return bench_sql(store,
    "BEGIN;"
    "DELETE FROM noc_goal_settings;"
    "INSERT OR REPLACE INTO noc_roots VALUES('survey','Survey lead',1),('review','Sample reviewer',0);"
    "INSERT OR REPLACE INTO noc_goal_catalog VALUES(1,'["
    "{\"id\":\"survey\",\"name\":\"Survey lead\",\"allowedAgents\":[\"review\"]},"
    "{\"id\":\"review\",\"name\":\"Sample reviewer\",\"thinkingLevel\":\"low\","
    "\"thinkingLevels\":[\"low\",\"high\"]}]');"
    "INSERT OR REPLACE INTO noc_transcripts VALUES('" BENCH_CHILD "','fixture',0,2);"
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,card) VALUES"
    "(2,'" BENCH_CHILD "','bench-child-note',1704067502,'Review worker','" EXTRA_CHILD_NOTE "','answer');"
    /* Real sort data: distinct creation times, rather than ID tie-breaking
     * that would leave the same 383 rows in order after flipping the selector. */
    "UPDATE requests SET received=strftime('%Y-%m-%dT%H:%M:%SZ',1704067200+"
    "CAST(substr(id,-4) AS INTEGER),'unixepoch') WHERE id GLOB 'request-bench-[0-9]*';"
    /* Replace two read, non-leading goals with a request-only and a run-only
     * row. All scope exposes both, the rich combined unit, and the Pi row. */
    "DELETE FROM sessions WHERE key='bench-root-0383';"
    "UPDATE requests SET status='queued',received='2024-01-01T23:59:58Z',run='',"
    "goal='" EXTRA_JOB_TITLE "' WHERE id='" EXTRA_JOB "';"
    "DELETE FROM requests WHERE id='request-bench-0382';"
    "UPDATE sessions SET m_request='',m_run='" EXTRA_RUN "',m_kind='lead',modified=1704153599,"
    "title='" EXTRA_RUN_TITLE "' WHERE key='" EXTRA_RUN_SESSION "';"
    "INSERT OR REPLACE INTO noc_transcripts VALUES('" EXTRA_RUN_SESSION "','fixture',0,2);"
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,card) VALUES"
    "(2,'" EXTRA_RUN_SESSION "','bench-run-note',1704067500,'Survey agent','" EXTRA_RUN_NOTE "','answer');"
    "UPDATE rec_items SET read=0 WHERE stage=0 AND id IN (printf('%064x',21095),printf('%064x',21093));"
    "INSERT OR REPLACE INTO rec_sources VALUES(0,'" EXTRA_ARCHIVE_FEED "','Archived Dispatches',0,0,1);"
    "INSERT OR REPLACE INTO rec_news_known VALUES(0,'" EXTRA_ARCHIVE_FEED "');"
    "INSERT OR REPLACE INTO rec_items VALUES(0,printf('%064x',21100),'" EXTRA_ARCHIVE_FEED "',"
    "1700010000000,'" EXTRA_ARCHIVE_TITLE "','Reporter','','Retired feed','full','bench-news-body',1);"
    "UPDATE rec_items SET read=1 WHERE stage=0 AND id=printf('%064x',1002);"
    "UPDATE rec_podcasts SET listened=1704153600200,completed=1704153600200"
    " WHERE stage=0 AND id=printf('%064x',1002);"
    "UPDATE rec_podcasts SET position=250000,listened=1704153600100"
    " WHERE stage=0 AND id=printf('%064x',1003);"
    /* One native thread has the same opaque message ID in two placements.
     * The Archive member has its own reference and body, not a subject match. */
    "CREATE TABLE IF NOT EXISTS mail_thread_members(a TEXT,root TEXT,pos INTEGER,f TEXT,id TEXT,PRIMARY KEY(a,root,pos));"
    "UPDATE mail_catalog SET role='local' WHERE a='bench-account' AND f='';"
    "INSERT OR REPLACE INTO mail_pages VALUES('bench-archive-page','bench-account','bench-archive',0,0,1,0);"
    "INSERT OR REPLACE INTO mail_items VALUES('bench-archive-page','bench-envelope-001',"
    "'" EXTRA_MAIL_SUBJECT "','Archive crew','bench-archive-ref');"
    "INSERT OR REPLACE INTO documents VALUES(4,'bench-account','bench-envelope-001','bench-archive',-1,'rf-md-1',"
    "'bench-archive-ref',1,'',length('# " EXTRA_MAIL_HEAD "'),'# " EXTRA_MAIL_HEAD "','[]','" EXTRA_MAIL_SUBJECT "','Archive crew');"
    "INSERT OR REPLACE INTO mail_thread_members VALUES"
    "('bench-account','bench-envelope-001',1,'bench-inbox','bench-envelope-001'),"
    "('bench-account','bench-envelope-001',2,'bench-archive','bench-envelope-001');COMMIT;") &&
    rf_store_pref_set(store,"ui.theme","after-hours")==SQLITE_OK;
}

static int extra_control(App *app,int id)
{
  SDL_Rect b;
  if (!box_for(app,id,&b)) return 0;
  int x=b.x+b.w/2,y=b.y+b.h/2;
  int offset=app->pane->presentation.offset;
  return x>=0 && x<app->width && y>=0 && y<app->height &&
    b.y+b.h+offset<=app->height && hit(app,x,y)==id;
}

static int extra_goal(App *app,int menu,int selected,int priority,int bound,int level)
{
  const Pane *p=app->pane;
  const RFRoots *r=&p->roots;
  if (!bench_goals(app) || !p->goal_open || p->list_menu!=menu || p->notice ||
      p->draft[0] || p->writing || app->text_pane || compose_ready(app) ||
      r->count!=2 || r->selected!=selected || r->priority!=priority || r->bound!=bound ||
      r->nroles!=2 || strcmp(r->ids[0],"survey") || strcmp(r->names[0],"Survey lead") ||
      strcmp(r->ids[1],"review") || strcmp(r->names[1],"Sample reviewer") ||
      strcmp(r->roles[1].id,"review") || r->roles[1].level!=level) return 0;
  if (!menu) {
    SDL_Rect submit;
    return extra_control(app,ELEM_GOAL_CANCEL) && extra_control(app,ELEM_COMPOSER) &&
      extra_control(app,ELEM_ROOT) && extra_control(app,ELEM_PRIORITY) &&
      extra_control(app,ELEM_BOUND) && extra_control(app,ELEM_LEVEL+1) && !box_for(app,ELEM_QUEUE,&submit);
  }
  const char *titles[RF_ROOT_LIMIT]; int values[RF_ROOT_LIMIT],current;
  int count=goal_choices(p,menu,titles,values,&current);
  const char *choice=menu==ELEM_ROOT ? "Sample reviewer" : menu==ELEM_PRIORITY ? "Background" :
    menu==ELEM_BOUND ? "4 hours" : "High";
  int option=menu==ELEM_ROOT || menu==ELEM_LEVEL+1 ? 1 : 2;
  return count>option && current==0 && !strcmp(titles[option],choice) &&
    extra_control(app,ELEM_ROOT_OPTION+current) && extra_control(app,ELEM_ROOT_OPTION+option);
}

static int extra_form(App *a)     { return extra_goal(a,0,0,0,0,2); }
static int extra_root(App *a)     { return extra_goal(a,ELEM_ROOT,0,0,0,2); }
static int extra_root_set(App *a) { return extra_goal(a,0,1,0,0,2); }
static int extra_priority(App *a) { return extra_goal(a,ELEM_PRIORITY,1,0,0,2); }
static int extra_prio_set(App *a) { return extra_goal(a,0,1,2,0,2); }
static int extra_bound(App *a)    { return extra_goal(a,ELEM_BOUND,1,2,0,2); }
static int extra_bound_set(App *a){ return extra_goal(a,0,1,2,2,2); }
static int extra_level(App *a)    { return extra_goal(a,ELEM_LEVEL+1,1,2,2,2); }
static int extra_level_set(App *a){ return extra_goal(a,0,1,2,2,4); }

static int extra_sort_menu(App *app,int previous,int next)
{
  const Pane *p=app->pane;
  RFMenuItem items[RF_ROOT_LIMIT];
  if (!sessions_mode(app) || p->list_menu!=ELEM_SORT || (int)p->q.sort!=previous) return 0;
  RFMenu menu=floor_menu(p,items);
  return menu.count==2 && items[previous].checked && !items[next].checked &&
    !strcmp(items[0].title,"Newest") && !strcmp(items[1].title,"Oldest") &&
    extra_control(app,ELEM_SORT_OPTION+next);
}

static int extra_sort_old(App *a) { return extra_sort_menu(a,RF_SORT_NEWEST,RF_SORT_OLDEST); }
static int extra_sort_new(App *a) { return extra_sort_menu(a,RF_SORT_OLDEST,RF_SORT_NEWEST); }

static int extra_goal_rows(App *app,int unread)
{
  const Pane *p=app->pane;
  int count=unread ? (BENCH_GOALS-1)/3 : BENCH_GOALS;
  RFRange visible=bench_visible_rows(app);
  if (!sessions_mode(app) || p->q.scope!=RF_SCOPE_MANAGED || p->q.sort!=RF_SORT_OLDEST ||
      p->q.unread!=unread || p->count!=count || p->smodel.count!=(size_t)count ||
      visible.first || !visible.end || visible.end>(size_t)count) return 0;
  for (size_t i=0;i<visible.end;++i) {
    int n=unread ? 3*((int)i+1) : (int)i+1;
    char key[64], title[80];
    snprintf(key,sizeof key,"request-bench-%04d",n);
    snprintf(title,sizeof title,"Synthetic goal %04d: Review field samples",n);
    const RFUnit *u=&p->smodel.units[i];
    if (strcmp(u->key,key) || strcmp(u->title,title) || u->unread!=(n%3==0)) return 0;
  }
  return 1;
}

static int extra_oldest(App *a) { return extra_goal_rows(a,0); }
static int extra_unread(App *a) { return extra_goal_rows(a,1); }

static int extra_scope_menu(App *app)
{
  RFMenuItem items[RF_ROOT_LIMIT];
  if (!bench_scope(app)) return 0;
  RFMenu menu=floor_menu(app->pane,items);
  return menu.count==3 && items[RF_SCOPE_MANAGED].checked && !items[RF_SCOPE_ALL].checked &&
    !strcmp(items[RF_SCOPE_ALL].title,"All") && extra_control(app,ELEM_SCOPE_OPTION+RF_SCOPE_ALL);
}

static int extra_floor_all(App *app)
{
  const Pane *p=app->pane;
  int count=BENCH_GOALS+BENCH_PI_SESSIONS;
  RFRange visible=bench_visible_rows(app);
  if (!sessions_mode(app) || p->q.scope!=RF_SCOPE_ALL || p->q.sort!=RF_SORT_NEWEST || p->q.unread ||
      p->count!=count || p->smodel.count!=(size_t)count || visible.first || visible.end<=EXTRA_JOB_ROW) return 0;
  const RFUnit *u=p->smodel.units;
  return !u[0].managed && !strcmp(u[0].session_key,BENCH_PI) &&
    !strcmp(u[EXTRA_COMBINED_ROW].request_id,BENCH_GOAL) &&
    !strcmp(u[EXTRA_COMBINED_ROW].run_id,"bench-rich-run") &&
    !strcmp(u[EXTRA_COMBINED_ROW].session_key,BENCH_ROOT) &&
    !strcmp(u[EXTRA_RUN_ROW].run_id,EXTRA_RUN) && !*u[EXTRA_RUN_ROW].request_id &&
    !strcmp(u[EXTRA_RUN_ROW].session_key,EXTRA_RUN_SESSION) &&
    !strcmp(u[EXTRA_JOB_ROW].request_id,EXTRA_JOB) && !u[EXTRA_JOB_ROW].has_session &&
    extra_control(app,ELEM_ROWS+EXTRA_JOB_ROW);
}

static int extra_combined_detail(App *app)
{
  const Pane *p=app->pane;
  return bench_chat(app) && p->floor_destination==LINK_JOB && !strcmp(p->floor_id,BENCH_GOAL);
}

static int extra_run_detail(App *app)
{
  const Pane *p=app->pane;
  RFRange rows=bench_visible_rows(app);
  return p->module==RF_FLOOR && p->screen==DETAIL && p->session_detail && p->session_managed &&
    !p->request_only && !*p->request_id && p->floor_destination==LINK_RUN && !strcmp(p->floor_id,EXTRA_RUN) &&
    !strcmp(p->thread,EXTRA_RUN_SESSION) && !strcmp(p->title,EXTRA_RUN_TITLE) &&
    p->count==1 && p->win_n==1 && rows.end>rows.first &&
    !strcmp(p->win_entries[0].id,"bench-run-note") && !strcmp(p->win_entries[0].text,EXTRA_RUN_NOTE);
}

static int extra_job_detail(App *app)
{
  const Pane *p=app->pane;
  return p->module==RF_FLOOR && p->screen==DETAIL && p->session_detail && p->session_managed &&
    p->request_only && p->floor_destination==LINK_JOB && !strcmp(p->floor_id,EXTRA_JOB) &&
    !strcmp(p->thread,EXTRA_JOB) && !strcmp(p->request_id,EXTRA_JOB) && !strcmp(p->title,EXTRA_JOB_TITLE) &&
    !p->count && !strcmp(p->toast,"Waiting for session") && extra_control(app,ELEM_BACK);
}

static int extra_more(App *app)
{
  return bench_chat(app) && app->pane->more_open && extra_control(app,ELEM_ORDER) &&
    extra_control(app,ELEM_MENU_CLOSE);
}

static int extra_tiers(App *app)
{
  RFMenuItem items[RF_ROOT_LIMIT];
  if (!bench_chat(app) || !app->pane->tier_open) return 0;
  RFMenu menu=floor_menu(app->pane,items);
  if (menu.count!=4 || !items[1].checked || strcmp(items[1].title,"2 · Conversation")) return 0;
  for (int i=0;i<menu.count;++i) if (!extra_control(app,ELEM_TIER1+i)) return 0;
  return 1;
}

static int extra_roster(App *app)
{
  const Pane *p=app->pane;
  return bench_agents(app) && !p->agent_first &&
    !strcmp(p->smodel.children[p->agent_begin].title,"Sample review worker") && extra_control(app,ELEM_AGENT+1);
}

static int extra_child(App *app)
{
  const Pane *p=app->pane;
  RFRange rows=bench_visible_rows(app);
  return p->module==RF_FLOOR && p->screen==DETAIL && p->session_detail && p->session_managed &&
    !strcmp(p->group,BENCH_GOAL) && !strcmp(p->thread,BENCH_CHILD) &&
    !strcmp(p->title,"Sample review worker") && p->count==1 && rows.first==0 && rows.end==1 &&
    p->win_first==0 && p->win_n==1 && !strcmp(p->win_entries[0].id,"bench-child-note") &&
    !strcmp(p->win_entries[0].text,EXTRA_CHILD_NOTE);
}

static int extra_stats_offline(App *app)
{
  const Pane *p=app->pane;
  /* There is no committed statistics projection. Exercise the real offline
   * screen, not a manufactured worker reply or directly populated chart. */
  return bench_chat(app) && p->stats_open && !p->stats_ready && !p->stats_loading &&
    !app->noc && app->height-p->presentation.offset>=129 && extra_control(app,ELEM_STATCLOSE);
}

static int extra_podcast_list(App *app,const char *scope,const char *title,int count,int first,
                              int unread,int64_t position,int64_t listened)
{
  const Pane *p=app->pane;
  if (p->module!=RF_REC || p->workspace!=REC_ITEMS || !p->rec.podcast || strcmp(p->thread,scope) ||
      strcmp(p->title,title) || p->count!=count) return 0;
  if (!count) return !p->rec.n && list_height(app)>48; /* Real empty label. */
  RFRange visible=bench_visible_rows(app);
  if (visible.first || !bench_window_contains(visible,p->rec.first,p->rec.n)) return 0;
  const RFRecRow *r=&p->rec.rows[0];
  char id[65],name[80];
  snprintf(id,sizeof id,"%064x",1000+first);
  snprintf(name,sizeof name,"Synthetic episode %04d: Test broadcast",first);
  return !strcmp(r->id,id) && !strcmp(r->title,name) && r->unread==unread &&
    r->episode.position==position && r->episode.listened==listened;
}

static int extra_progress(App *a)   { return extra_podcast_list(a,"in-progress","In Progress",1,3,1,250000,1704153600100LL); }
static int extra_unplayed(App *a)   { return extra_podcast_list(a,"unplayed","Unplayed",BENCH_EPISODES-1,6144,1,0,0); }
static int extra_downloaded(App *a) { return extra_podcast_list(a,"downloaded","Downloaded on this device",0,0,0,0,0); }
static int extra_pod_history(App *a){ return extra_podcast_list(a,"history","History",2,2,0,0,1704153600200LL); }
static int extra_played(App *a)     { return extra_podcast_list(a,"played","Played",1,2,0,0,1704153600200LL); }
static int extra_all(App *a)        { return extra_podcast_list(a,"all","All episodes",BENCH_EPISODES,6144,1,0,0); }

#define EXTRA_SHOW_ROW ((int)SDL_arraysize(rec_podcast_menu))
#define EXTRA_SHOW_ID "0000000000000000000000000000000000000000000000000000000000000001"
static int extra_show_visible(App *app)
{
  const RFRecView *v=&app->pane->rec;
  int i=EXTRA_SHOW_ROW-v->first;
  return bench_podcasts(app) && i>=0 && i<v->n && !strcmp(v->rows[i].id,EXTRA_SHOW_ID) &&
    !strcmp(v->rows[i].title,"Station 01") && extra_control(app,ELEM_ROWS+EXTRA_SHOW_ROW);
}

static int extra_show(App *a)
{ return extra_podcast_list(a,EXTRA_SHOW_ID,"Station 01",96,6144,1,0,0); }

static int extra_history_notes(App *app)
{
  const Pane *p=app->pane;
  const RFMarkdown *doc=&p->rec.document;
  const char *head=p->rec.loaded ? rf_md_copy(doc,0) : NULL;
  return p->module==RF_REC && p->workspace==REC_READER && p->rec.podcast && p->rec.seen &&
    !strcmp(p->title,"Synthetic episode 0002: Test broadcast") && doc->frame==app->frame &&
    head && !strcmp(head,BENCH_NOTES);
}

static int extra_device_job(App *app,int detail)
{
  const RFMediaPane *v=app->pane->media;
  RFRange rows=bench_visible_rows(app);
  int min_rows=detail ? 5 : 1;
  return bench_rec_route(app->pane,REC_MEDIA,LINK_REC_DOWNLOADS) && v && v->table==RF_MEDIA_DEVICE_JOBS &&
    v->object==detail && !rows.first && rows.end>=(size_t)min_rows && v->n>=min_rows &&
    (detail ? !strcmp(v->key.id,BENCH_DEVICE_JOB) : v->count==1) &&
    !strcmp(v->rows[0].key.id,BENCH_DEVICE_JOB) && !strcmp(v->rows[0].entry.label.item.id,BENCH_VIDEO) &&
    !strcmp(v->lines[0].title,BENCH_VIDEO_TITLE) && strstr(v->lines[0].sub,"Failed before transfer") &&
    (!detail || (!strcmp(v->lines[1].title,"No longer available") &&
      !strcmp(v->lines[3].title,"This Device transfer") && v->lines[4].kind==MV_ROUTE &&
      v->lines[4].value==LINK_REC_VIDEO && !strcmp(v->lines[4].title,"Open video")));
}

static int extra_device_list(App *a) { return extra_device_job(a,0); }
static int extra_device_detail(App *a) { return extra_device_job(a,1); }

static int extra_video(App *app)
{
  const RFMediaPane *v=app->pane->media;
  RFRange rows=bench_visible_rows(app);
  return bench_rec_route(app->pane,REC_MEDIA,LINK_REC_VIDEO) && v && v->object &&
    !strcmp(v->key.id,BENCH_VIDEO) && !strcmp(v->rows[0].entry.label.item.id,BENCH_VIDEO) &&
    !rows.first && rows.end>=2 && v->n>=2 && !strcmp(v->lines[0].title,BENCH_VIDEO_TITLE) &&
    strstr(v->lines[0].sub,"Synthetic field station");
}

static int extra_no_copies(App *app,RFMediaTable table,const char *text)
{
  const RFMediaPane *v=app->pane->media;
  return bench_rec_route(app->pane,REC_MEDIA,LINK_REC_DOWNLOADS) && v && v->table==table &&
    !v->object && !v->count && v->n==1 && v->lines[0].kind==MV_INFO &&
    !strcmp(v->lines[0].title,text) && bench_visible_rows(app).end==1;
}

static int extra_on_rec(App *a) { return extra_no_copies(a,RF_MEDIA_REC_COPIES,"No cached results"); }
static int extra_on_device(App *a) { return extra_no_copies(a,RF_MEDIA_DEVICE_COPIES,"Nothing here"); }

static int extra_mail(App *app,int member)
{
  const Pane *p=app->pane;
  const RFMailView *m=&p->mail;
  const RFMailDocument *d=&m->document;
  if (p->module!=RF_MESS || p->workspace!=MAIL_READ || !m->local || m->status || m->loading ||
      m->pending || !m->cached_only || m->query.thread!=member ||
      strcmp(m->query.account,"bench-account") || strcmp(m->query.folder,"bench-inbox") ||
      strcmp(m->query.key,"bench-envelope-001") || d->state!=RF_DOC_READY || !d->text ||
      !d->doc || d->doc->frame!=app->frame || !extra_control(app,ELEM_MAIL_THREAD)) return 0;
  if (!member) return bench_mail_reader(app);
  if (m->members!=2 || strcmp(d->member_key,"bench-envelope-001") ||
      strcmp(d->member_folder,member==1 ? "bench-inbox" : "bench-archive")) return 0;
  RFRange rows=bench_visible_rows(app);
  const char *head=rf_md_copy(d->doc,0);
  const char *subject=member==1 ? BENCH_SUBJECT "\n" : EXTRA_MAIL_SUBJECT "\n";
  SDL_Rect disabled;
  return !rows.first && head && rows.end>(size_t)(d->header_rows+d->doc->blocks[0].row) &&
    !strncmp(d->text,subject,strlen(subject)) && !strcmp(head,member==1 ? BENCH_MAIL_HEAD : EXTRA_MAIL_HEAD) &&
    extra_control(app,member==1 ? ELEM_MAIL_NEXT : ELEM_MAIL_PREV) &&
    !box_for(app,member==1 ? ELEM_MAIL_PREV : ELEM_MAIL_NEXT,&disabled);
}

static int extra_mail_message(App *a) { return extra_mail(a,0); }
static int extra_mail_first(App *a)   { return extra_mail(a,1); }
static int extra_mail_second(App *a)  { return extra_mail(a,2); }

static int extra_calendar_day(App *app,RFCivil day)
{
  const Pane *p=app->pane;
  const BunkView *v=&p->bunk;
  if (!rf_date_compare(day,bench_day)) return bench_calendar(app);
  if (p->module!=RF_BUNK || p->workspace!=BUNK_VIEW || v->kind!=LINK_DAY || v->panel!=BUNK_MAIN ||
      !v->valid || !v->meta.ready || rf_date_compare(v->day,day) || !bunk_covered(v,day) ||
      p->count!=BENCH_EVENTS+1 || v->message || v->agenda.empty!=rf_date_distance(v->meta.first,day)) return 0;
  for (int i=0;i<v->days;i++)
    if (!rf_date_compare(v->grid[i],day)) return !v->dots[i] && extra_control(app,BUNK_DAY+i);
  return 0;
}

static int extra_calendar_prev(App *a)
{ return extra_calendar_day(a,rf_date_add_months(bench_day,-1)); }

/* Returning with the arrow preserves the day clamped by the previous month. */
static RFCivil extra_calendar_returned(void)
{ return rf_date_add_months(rf_date_add_months(bench_day,-1),1); }

static int extra_calendar_next(App *a)
{ return extra_calendar_day(a,extra_calendar_returned()); }

/* Select a different, visible month in the same year, including December. */
static int extra_month_choice(void) { return bench_day.month==12 ? 11 : bench_day.month+1; }
static int extra_month_control(void) { return ELEM_ROWS+extra_month_choice()-1; }
static int extra_month_picker(App *a)
{ return bench_months(a) && extra_control(a,extra_month_control()); }
static int extra_month_selected(App *a)
{ return extra_calendar_day(a,rf_date_add_months(extra_calendar_returned(),extra_month_choice()-bench_day.month)); }

static int extra_news_menu(App *app)
{
  const RFRecView *v=&app->pane->rec;
  return bench_news_feeds(app) && v->rows[0].role==REC_ALL && v->rows[1].role==REC_UNREAD &&
    v->rows[2].role==REC_HISTORY && !strcmp(v->rows[0].id,"all") && !strcmp(v->rows[1].id,"unread") &&
    !strcmp(v->rows[2].id,"history") && extra_control(app,ELEM_ROWS+2);
}

static int extra_news(App *app,const char *scope,const char *title,int count)
{
  const Pane *p=app->pane;
  const RFRecView *v=&p->rec;
  RFRange rows=bench_visible_rows(app);
  if (p->module!=RF_REC || p->workspace!=REC_ITEMS || v->podcast || strcmp(p->thread,scope) ||
      strcmp(p->title,title) || p->count!=count || rows.first || !bench_window_contains(rows,v->first,v->n)) return 0;
  int history=!strcmp(scope,"history"), unread=!strcmp(scope,"unread");
  for (size_t i=0;i<rows.end;i++) {
    int n=history ? 100 : unread ? 95-2*(int)i : BENCH_NEWS-(int)i;
    char id[65], expected[RF_TITLE_SIZE];
    snprintf(id,sizeof id,"%064x",21000+n);
    if (history) strcpy(expected,EXTRA_ARCHIVE_TITLE);
    else snprintf(expected,sizeof expected,"Synthetic news %03d: Survey notebook",n);
    const RFRecRow *r=&v->rows[i];
    if (strcmp(r->id,id) || strcmp(r->title,expected) || r->unread!=(n==95 || n==93) ||
        !strstr(r->sub,history ? "Archived Dispatches" : "Field Station Dispatches")) return 0;
  }
  return extra_control(app,ELEM_BACK);
}

static int extra_news_all(App *a) { return extra_news(a,"all","All articles",BENCH_NEWS); }
static int extra_news_unread(App *a) { return extra_news(a,"unread","Unread",2); }
static int extra_news_history(App *a) { return extra_news(a,"history","History",1); }

static int extra_cleanroom(App *a)
{ return bench_home(a) && a->theme==&rf_cleanroom && a->ui.theme==a->theme && extra_control(a,ELEM_FINISH); }
static int extra_after_hours(App *a)
{ return bench_home(a) && a->theme==&rf_after_hours && a->ui.theme==a->theme && extra_control(a,ELEM_FINISH); }

#define TAP(name,id,check,layer) {name,BENCH_TAP,id,check,layer,0}
#define SLIDE(name,id,check) {name,BENCH_SLIDE,id,check,0,0}
#define ROOM(name,id,check) {name,BENCH_ROOM,id,check,0,0}
static const BenchStep journey_extras[] = {
  ROOM("extras-rec-home",ELEM_BACK,bench_home),
  ROOM("extras-floor",ELEM_FLOOR,bench_goals),
  TAP("floor-new-goal",ELEM_NEW_GOAL,extra_form,PRESENT_GOAL),
  TAP("goal-agent-picker",ELEM_ROOT,extra_root,PRESENT_GOAL),
  TAP("goal-select-agent",ELEM_ROOT_OPTION+1,extra_root_set,PRESENT_GOAL),
  TAP("goal-priority-picker",ELEM_PRIORITY,extra_priority,PRESENT_GOAL),
  TAP("goal-select-priority",ELEM_ROOT_OPTION+2,extra_prio_set,PRESENT_GOAL),
  TAP("goal-time-picker",ELEM_BOUND,extra_bound,PRESENT_GOAL),
  TAP("goal-select-time",ELEM_ROOT_OPTION+2,extra_bound_set,PRESENT_GOAL),
  TAP("goal-thinking-picker",ELEM_LEVEL+1,extra_level,PRESENT_GOAL),
  TAP("goal-select-thinking",ELEM_ROOT_OPTION+1,extra_level_set,PRESENT_GOAL),
  TAP("goal-cancel",ELEM_GOAL_CANCEL,bench_goals,0),
  TAP("floor-sort-menu",ELEM_SORT,extra_sort_old,PRESENT_MENU),
  TAP("floor-oldest",ELEM_SORT_OPTION+RF_SORT_OLDEST,extra_oldest,0),
  TAP("floor-unread-on",ELEM_UNREAD,extra_unread,0),
  TAP("floor-unread-off",ELEM_UNREAD,extra_oldest,0),
  TAP("floor-sort-restore-menu",ELEM_SORT,extra_sort_new,PRESENT_MENU),
  TAP("floor-newest",ELEM_SORT_OPTION+RF_SORT_NEWEST,bench_goals,0),
  SLIDE("extras-floor-goal",ELEM_ROWS,bench_chat),
  TAP("floor-more",ELEM_MORE,extra_more,PRESENT_ACTIONS),
  TAP("floor-more-cancel",ELEM_MENU_CLOSE,bench_chat,0),
  TAP("floor-transcript-tier-menu",ELEM_TIER,extra_tiers,PRESENT_MENU),
  TAP("floor-keep-conversation-tier",ELEM_TIER2,bench_chat,0),
  TAP("floor-statistics-offline",ELEM_TOOL0+3,extra_stats_offline,PRESENT_STATS),
  TAP("floor-statistics-done",ELEM_STATCLOSE,bench_chat,0),
  TAP("floor-participant-picker",ELEM_AGENTS,extra_roster,PRESENT_AGENTS),
  SLIDE("floor-select-participant",ELEM_AGENT+1,extra_child),
  SLIDE("floor-participant-back-to-goals",ELEM_BACK,bench_goals),
  TAP("floor-all-scope-menu",ELEM_SCOPE,extra_scope_menu,PRESENT_MENU),
  TAP("floor-all",ELEM_SCOPE_OPTION+RF_SCOPE_ALL,extra_floor_all,0),
  SLIDE("floor-combined-detail",ELEM_ROWS+EXTRA_COMBINED_ROW,extra_combined_detail),
  SLIDE("floor-combined-back",ELEM_BACK,extra_floor_all),
  SLIDE("floor-run-detail",ELEM_ROWS+EXTRA_RUN_ROW,extra_run_detail),
  SLIDE("floor-run-back",ELEM_BACK,extra_floor_all),
  SLIDE("floor-job-detail",ELEM_ROWS+EXTRA_JOB_ROW,extra_job_detail),
  SLIDE("floor-job-back",ELEM_BACK,extra_floor_all),
  ROOM("extras-floor-home",ELEM_BACK,bench_home),
  ROOM("extras-bunk",ELEM_BUNK,bench_bunk_menu),
  SLIDE("extras-bunk-calendar",ELEM_ROWS+1,bench_calendar),
  TAP("bunk-prev-month",BUNK_PREV,extra_calendar_prev,0),
  TAP("bunk-next-month",BUNK_NEXT,extra_calendar_next,0),
  TAP("extras-bunk-month-picker",BUNK_MONTH,extra_month_picker,0),
  TAP("bunk-select-month",BENCH_MONTH_CHOICE,extra_month_selected,0),
  TAP("extras-bunk-today",BUNK_TODAY,bench_calendar,0),
  TAP("extras-bunk-calendar-back",ELEM_BACK,bench_bunk_menu,0),
  TAP("extras-bunk-home",ELEM_BACK,bench_home,0),
  ROOM("extras-rec",ELEM_REC,bench_rec_menu),
  SLIDE("extras-news",ELEM_ROWS,extra_news_menu),
  SLIDE("news-all",ELEM_ROWS,extra_news_all),
  SLIDE("news-all-back",ELEM_BACK,extra_news_menu),
  SLIDE("news-unread",ELEM_ROWS+1,extra_news_unread),
  SLIDE("news-unread-back",ELEM_BACK,extra_news_menu),
  SLIDE("news-history",ELEM_ROWS+2,extra_news_history),
  SLIDE("news-history-back",ELEM_BACK,extra_news_menu),
  SLIDE("extras-news-back",ELEM_BACK,bench_rec_menu),
  SLIDE("extras-podcasts",ELEM_ROWS+1,bench_podcasts),
  SLIDE("podcast-in-progress",ELEM_ROWS+1,extra_progress),
  SLIDE("progress-back",ELEM_BACK,bench_podcasts),
  SLIDE("podcast-unplayed",ELEM_ROWS+2,extra_unplayed),
  SLIDE("unplayed-back",ELEM_BACK,bench_podcasts),
  SLIDE("podcast-downloaded-empty",ELEM_ROWS+3,extra_downloaded),
  SLIDE("downloaded-back",ELEM_BACK,bench_podcasts),
  SLIDE("podcast-history",ELEM_ROWS+4,extra_pod_history),
  SLIDE("podcast-history-notes",ELEM_ROWS,extra_history_notes),
  SLIDE("notes-back-to-history",ELEM_BACK,extra_pod_history),
  SLIDE("podcast-history-back",ELEM_BACK,bench_podcasts),
  SLIDE("podcast-played",ELEM_ROWS+5,extra_played),
  SLIDE("played-back",ELEM_BACK,bench_podcasts),
  SLIDE("podcast-all-episodes",ELEM_ROWS+6,extra_all),
  SLIDE("all-episodes-back",ELEM_BACK,bench_podcasts),
  {"podcast-scroll-to-shows",BENCH_DRAG,BENCH_NUDGE_UP,extra_show_visible,0,0},
  SLIDE("podcast-show",ELEM_ROWS+EXTRA_SHOW_ROW,extra_show),
  SLIDE("show-back",ELEM_BACK,extra_show_visible),
  SLIDE("extras-podcast-back-to-rec",ELEM_BACK,bench_rec_menu),
  SLIDE("extras-youtube-downloads",ELEM_ROWS+3,bench_downloads),
  SLIDE("extras-youtube-rec-jobs",ELEM_ROWS+1,bench_jobs),
  SLIDE("rec-jobs-back",ELEM_BACK,bench_downloads),
  SLIDE("youtube-device-jobs",ELEM_ROWS+2,extra_device_list),
  SLIDE("youtube-device-job-detail",ELEM_ROWS,extra_device_detail),
  SLIDE("youtube-device-job-video",ELEM_ROWS+4,extra_video),
  SLIDE("device-video-back-to-job",ELEM_BACK,extra_device_detail),
  SLIDE("device-job-back",ELEM_BACK,extra_device_list),
  SLIDE("device-jobs-back",ELEM_BACK,bench_downloads),
  SLIDE("youtube-on-rec-empty",ELEM_ROWS+3,extra_on_rec),
  SLIDE("on-rec-back",ELEM_BACK,bench_downloads),
  SLIDE("youtube-on-device-empty",ELEM_ROWS+4,extra_on_device),
  SLIDE("on-device-back",ELEM_BACK,bench_downloads),
  SLIDE("extras-downloads-back-to-rec",ELEM_BACK,bench_rec_menu),
  ROOM("extras-rec-home-from-downloads",ELEM_BACK,bench_home),
  ROOM("extras-mess",ELEM_MESS,bench_mess_menu),
  SLIDE("photo-chats",ELEM_ROWS,bench_mess_list),
  SLIDE("photo-small-chat",ELEM_ROWS+BENCH_PHOTO_SMALL_ROW,bench_photo_small_chat),
  TAP("photo-small-open",BENCH_PHOTO_BUBBLE,bench_photo_small_open,PRESENT_PHOTO),
  TAP("photo-small-done",ELEM_PHOTO_DONE,bench_photo_small_chat,0),
  SLIDE("photo-small-back",ELEM_BACK,bench_mess_list),
  SLIDE("photo-large-chat",ELEM_ROWS+BENCH_PHOTO_LARGE_ROW,bench_photo_large_chat),
  TAP("photo-large-open",BENCH_PHOTO_BUBBLE,bench_photo_large_open,PRESENT_PHOTO),
  TAP("photo-large-done",ELEM_PHOTO_DONE,bench_photo_large_chat,0),
  SLIDE("photo-large-back",ELEM_BACK,bench_mess_list),
  SLIDE("photo-back-to-mess",ELEM_BACK,bench_mess_menu),
  SLIDE("extras-mail-accounts",ELEM_ROWS+1,bench_mail_accounts),
  SLIDE("extras-mail-folders",ELEM_ROWS,bench_mail_folders),
  SLIDE("extras-mail-inbox",ELEM_ROWS,bench_mail_inbox),
  SLIDE("extras-mail-message",ELEM_ROWS,extra_mail_message),
  TAP("mail-thread-first",ELEM_MAIL_THREAD,extra_mail_first,0),
  TAP("mail-thread-next",ELEM_MAIL_NEXT,extra_mail_second,0),
  TAP("mail-thread-previous",ELEM_MAIL_PREV,extra_mail_first,0),
  TAP("mail-thread-to-message",ELEM_MAIL_THREAD,extra_mail_message,0),
  SLIDE("extras-mail-back-to-inbox",ELEM_BACK,bench_mail_inbox),
  SLIDE("extras-mail-back-to-folders",ELEM_BACK,bench_mail_folders),
  SLIDE("extras-mail-back-to-accounts",ELEM_BACK,bench_mail_accounts),
  SLIDE("extras-mail-back-to-mess",ELEM_BACK,bench_mess_menu),
  ROOM("extras-mess-home",ELEM_BACK,bench_home),
  TAP("home-use-cleanroom",ELEM_FINISH,extra_cleanroom,0),
  TAP("home-use-after-hours",ELEM_FINISH,extra_after_hours,0),
};
#undef TAP
#undef SLIDE
#undef ROOM
