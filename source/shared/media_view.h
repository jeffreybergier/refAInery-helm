#ifndef RF_MEDIA_VIEW_H
#define RF_MEDIA_VIEW_H
#include "media_labels.h"
#include "podcast_cache.h"
#include "podcast_player.h"

/* Private shared SDL presentation. The only worker writes are explicit
 * controls and session observations; preparing rows is a committed read. */
enum { MEDIA_PAGE=12, MEDIA_LINES=36, MEDIA_SYNC_ROW=MEDIA_PAGE+1,
  MEDIA_REC_JOB_ROW, MEDIA_DEVICE_JOB_ROW };
typedef enum { MV_INFO, MV_ROUTE, MV_TABLE, MV_ROW, MV_FIRST, MV_MORE, MV_ACTION,
  MV_PLAY, MV_RESUME, MV_QUEUE, MV_TRANSPORT, MV_SEEK, MV_JOB } RFMediaLineKind;
typedef struct {
  RFMediaLineKind kind;
  int value, source;
  char title[256], sub[256];
} RFMediaLine;
typedef struct RFMediaPane {
  RFMediaTable table;
  RFMediaKey key, playlist, occurrence;
  RFMediaCursor after, next;
  RFMediaRow rows[MEDIA_DEVICE_JOB_ROW+1];
  RFMediaLine lines[MEDIA_LINES];
  size_t count;
  int n, valid, object, armed, scrub;
  size_t scrub_index;
  RFMediaKey scrub_item, scrub_occurrence;
  int64_t scrub_ms;
  uint64_t revision, resolving;
  RFMediaResult resolved;
} RFMediaPane;

static int go(App *,int);
static void select_screen(App *);
static void rec_invalidate(App *);

static const char *media_connection(const App *app)
{
  if (!app->media_worker) return "Media service unavailable";
  if (app->media_status.access==RF_ACCESS_REJECTED) return "REC access denied · Local files only";
  switch (app->media_status.connection) {
    case RF_MEDIA_CURRENT: return "REC projection current";
    case RF_MEDIA_STALE_REMOTE: return "Offline or sync failed · Cached REC catalog";
    case RF_MEDIA_REC_UNAVAILABLE: return "REC unavailable · Cached catalog";
    default: return "Checking REC and device downloads…";
  }
}

// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static const struct { RFDestination route; const char *title; } media_menu[]={
  {LINK_REC_NEWS,"News"}, {LINK_REC_PODCASTS,"Podcasts"}, {LINK_REC_YOUTUBE,"YouTube"},
  {LINK_REC_DOWNLOADS,"Downloads"}, {LINK_REC_HISTORY,"History"}, {LINK_REC_NOW,"Now Playing"}
};
// @relation(RF-SW-HELM-POD-001, scope=range_end)
static const struct { RFMediaTable table; const char *title; } media_downloads[]={
  {RF_MEDIA_REC_JOBS,"REC jobs"}, {RF_MEDIA_DEVICE_JOBS,"This Device jobs"},
  {RF_MEDIA_REC_COPIES,"On REC"}, {RF_MEDIA_DEVICE_COPIES,"On This Device"}
};
static const char *const media_actions[]={
  [RF_MEDIA_REFRESH]="Refresh YouTube catalog", [RF_MEDIA_ACQUIRE]="Download on REC",
  [RF_MEDIA_ACQUIRE_PLAYLIST]="Download confirmed playlist on REC", [RF_MEDIA_DEVICE_DOWNLOAD]="Download to This Device",
  [RF_MEDIA_REC_PAUSE]="Pause REC job", [RF_MEDIA_REC_RESUME]="Resume REC job",
  [RF_MEDIA_REC_CANCEL]="Cancel REC job", [RF_MEDIA_REC_RETRY]="Retry REC job",
  [RF_MEDIA_REC_REMOVE]="Remove file from REC", [RF_MEDIA_DEVICE_PAUSE]="Pause This Device job",
  [RF_MEDIA_DEVICE_RESUME]="Resume This Device job", [RF_MEDIA_DEVICE_CANCEL]="Cancel This Device job",
  [RF_MEDIA_DEVICE_RETRY]="Retry This Device job", [RF_MEDIA_DEVICE_REMOVE]="Remove file from This Device",
  [RF_MEDIA_HISTORY_REMOVE]="Forget this history entry", [RF_MEDIA_HISTORY_CLEAR]="Clear REC history"
};
static const char *media_heading(RFDestination route)
{
  for (size_t i=0;i<SDL_arraysize(media_menu);i++) if (route==media_menu[i].route) return media_menu[i].title;
  return route==LINK_REC_PLAYLIST ? "Playlist" :
    route==LINK_REC_VIDEO || route==LINK_REC_OCCURRENCE ? "Video" : "REC";
}

static void media_line(RFMediaPane *v,RFMediaLineKind kind,int value,int source,const char *title,const char *sub)
{
  if (v->n>=MEDIA_LINES) return;
  RFMediaLine *line=&v->lines[v->n++];
  line->kind=kind; line->value=value; line->source=source;
  sqlite3_snprintf(sizeof line->title,line->title,"%!.62s",title);
  sqlite3_snprintf(sizeof line->sub,line->sub,"%!.62s",sub ? sub : "");
}

static void media_info(RFMediaPane *v,const char *title,const char *sub)
{ media_line(v,MV_INFO,0,-1,title,sub); }

/* Credential rejection is not the same as an unavailable connection.
 * The podcast outbox is independent of the video catalog. */
static int podcast_rejected(const App *app)
{
  return app->sync.rec.state==RF_UNAUTHORIZED || app->media_status.access==RF_ACCESS_REJECTED ||
    (app->media_worker && !app->media_closing &&
      rf_media_worker_status(app->media_worker).access==RF_ACCESS_REJECTED);
}
static int media_reclaims_unusable(const RFMediaRow *row,RFMediaAction action)
{
  return action==RF_MEDIA_DEVICE_CANCEL && row && row->state==RF_MEDIA_JOB_FAILED &&
    (row->error==RF_MEDIA_CORRUPT || row->error==RF_MEDIA_MISSING) && row->entry.copy.bytes &&
    !(row->actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_RETRY));
}

static void media_action(App *app,RFMediaPane *v,RFMediaTable table,int index,RFMediaAction action)
{
  RFMediaRequest request;
  const RFMediaRow *row=index>=0 ? &v->rows[index] : NULL;
  if (rf_media_ui_request(&request,app->media_status.access,table,row,action)) {
    const char *hint=app->media_ticket ? "Waiting for acceptance…" :
      v->armed==(int)action+1 ? "Tap again to confirm" :
      app->media_status.connection==RF_MEDIA_STALE_REMOTE &&
      !rf_media_local_action(action) ? "Requires REC connectivity to settle" : NULL;
    if (!hint && action==RF_MEDIA_DEVICE_CANCEL && row && row->state==RF_MEDIA_JOB_FAILED &&
        !row->entry.copy.bytes && !row->job.id[0]) hint="Cancel, then choose Download again";
    media_line(v,MV_ACTION,action,index,media_reclaims_unusable(row,action) ?
      "Remove unusable file from This Device" : media_actions[action],hint);
  }
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
static void media_art_request(App *app,const RFMediaKey *key)
{
  if (!app->media_worker || !key->id[0] || app->background || app->media_status.connection!=RF_MEDIA_CURRENT) return;
  size_t slot=SDL_arraysize(app->media_art);
  for (size_t i=0;i<SDL_arraysize(app->media_art);i++) {
    if (rf_media_ui_key_equal(&app->media_art[i].key,key)) {
      app->media_art[i].stamp=++app->media_art_clock;
      return;
    }
    if (!app->media_art[i].pending && (slot==SDL_arraysize(app->media_art) ||
        app->media_art[i].stamp<app->media_art[slot].stamp)) slot=i;
  }
  if (slot==SDL_arraysize(app->media_art)) return;
  if (rf_media_worker_artwork(app->media_worker,key)!=RF_MEDIA_PENDING) return;
  if (app->media_art[slot].texture) SDL_DestroyTexture(app->media_art[slot].texture);
#if defined(__IPHONEOS__) || defined(__EMSCRIPTEN__)
  rf_media_platform_artwork((unsigned)slot,NULL,NULL,0,0);
#endif
  app->media_art[slot].texture=NULL;
  app->media_art[slot].pending=1;
  app->media_art[slot].stamp=++app->media_art_clock;
  app->media_art[slot].key=*key;
}

static void media_art_take(App *app)
{
  if (!app->media_worker) return;
  for (int i=0;i<16;i++) {
    RFMediaKey key={0};
    unsigned char *pixels=NULL;
    int w=0,h=0;
    RFMediaResult result=RF_MEDIA_EMPTY;
    if (rf_media_worker_artwork_take(app->media_worker,&key,&pixels,&w,&h,&result)!=RF_MEDIA_OK) break;
    for (size_t slot=0;slot<SDL_arraysize(app->media_art);slot++) {
      if (!rf_media_ui_key_equal(&app->media_art[slot].key,&key)) continue;
      app->media_art[slot].pending=0;
      app->dirty=1; /* An admission slot just opened for other visible rows. */
      if (result==RF_MEDIA_OK && app->media_status.access==RF_ACCESS_CONFIRMED &&
          pixels && w>0 && w<=512 && h>0 && h<=512) {
#if defined(__IPHONEOS__) || defined(__EMSCRIPTEN__)
        rf_media_platform_artwork((unsigned)slot,&key,pixels,w,h);
#endif
        SDL_Texture *texture=SDL_CreateTexture(app->renderer,SDL_PIXELFORMAT_ABGR8888,SDL_TEXTUREACCESS_STATIC,w,h);
        if (texture && SDL_UpdateTexture(texture,NULL,pixels,w*4)!=0) {
          SDL_DestroyTexture(texture);
          texture=NULL;
        }
        if (app->media_art[slot].texture) SDL_DestroyTexture(app->media_art[slot].texture);
        app->media_art[slot].texture=texture;
      }
      break;
    }
    free(pixels);
  }
}

static void media_forget_art(App *app)
{
  for (size_t i=0;i<SDL_arraysize(app->media_art);i++) {
    if (app->media_art[i].texture) SDL_DestroyTexture(app->media_art[i].texture);
#if defined(__IPHONEOS__) || defined(__EMSCRIPTEN__)
    rf_media_platform_artwork((unsigned)i,NULL,NULL,0,0);
#endif
    memset(&app->media_art[i],0,sizeof app->media_art[i]);
  }
}
// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-025, scope=range_end)

static void media_notice(App *app,const char *notice)
{
  Pane *p=&app->panes[app->leaf];
  p->notice=notice;
  p->toast[0]=0;
  app->dirty=1;
}

static void media_invalidate(App *app)
{
  for (int i=LIST;i<=app->leaf;i++) if (app->panes[i].media) app->panes[i].media->valid=0;
  app->dirty=1;
}

// @relation(RF-SW-MEDIA-HELM-001, RF-SW-MEDIA-HELM-006, RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static int media_open(App *app,RFDestination route,const RFMediaKey *key,RFMediaTable table,
    const RFMediaKey *playlist,const RFMediaKey *occurrence)
{
  RFMediaPane *v=NULL;
  int feeds=route==LINK_REC_NEWS || route==LINK_REC_PODCASTS;
  if (!feeds) {
    v=calloc(1,sizeof *v);
    if (!v) { media_notice(app,"Could not allocate media view"); return 0; }
    v->table=table;
    if (key) v->key=*key;
    if (playlist) v->playlist=*playlist;
    if (occurrence) v->occurrence=*occurrence;
    v->resolved=RF_MEDIA_OK;
  }
  if (!go(app,depth_of(app,app->pane)+1)) { free(v); return 0; }
  Pane *p=app->pane;
  p->media=v;
  p->module=RF_REC;
  p->screen=LIST;
  p->workspace=feeds ? REC_SOURCES : REC_MEDIA;
  p->rec.podcast=route==LINK_REC_PODCASTS;
  p->media_route=route;
  snprintf(p->title,sizeof p->title,"%s",media_heading(route));
  select_screen(app);
  return 1;
}

static void media_link_cancel(App *app)
{
  if (app->media_worker) rf_media_worker_link(app->media_worker,++app->media_link_generation,NULL);
}

static int media_link_start(App *app,const RFRoute *r)
{
  RFMediaKey key={0}, occurrence={0};
  int object=rf_route_media_object(r->kind), member=r->kind==LINK_REC_OCCURRENCE;
  if (object) { strcpy(key.scope,r->id[0]); strcpy(key.id,r->id[1]); }
  if (member) { strcpy(occurrence.scope,r->id[0]); strcpy(occurrence.id,r->id[2]); }
  RFMediaTable table=r->kind==LINK_REC_YOUTUBE || r->kind==LINK_REC_PLAYLIST ? RF_MEDIA_PLAYLISTS :
    r->kind==LINK_REC_HISTORY ? RF_MEDIA_HISTORY : RF_MEDIA_ITEMS;
  if (!media_open(app,r->kind,object && !member ? &key : NULL,table,
      member ? &key : NULL,member ? &occurrence : NULL)) return -1;
  RFMediaPane *v=app->pane->media;
  if (!object || !app->media_worker) return 1;
  v->resolving=++app->media_link_generation;
  v->resolved=RF_MEDIA_PENDING;
  /* Reuse the scoped playlist read/refresh; validate exact membership in the
   * committed UI projection, not in a new worker protocol or by row number. */
  RFRoute parent={.kind=LINK_REC_PLAYLIST};
  if (member) { strcpy(parent.id[0],key.scope); strcpy(parent.id[1],key.id); }
  rf_media_worker_link(app->media_worker,v->resolving,member ? &parent : r);
  return 0;
}

static int media_link_continue(App *app)
{
  RFMediaPane *v=app->pane->media;
  if (!v || !v->resolving) return 1;
  RFMediaResult result=rf_media_worker_link_result(app->media_worker,v->resolving);
  if (result==RF_MEDIA_PENDING) return 0;
  v->resolving=0;
  v->resolved=result;
  v->valid=0;
  app->dirty=1;
  return 1; /* Preserve the requested address and show its safe state. */
}
// @relation(RF-SW-MEDIA-HELM-001, RF-SW-MEDIA-HELM-006, RF-SW-HELM-POD-001, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-030, scope=range_start, role=Implementation)
static void media_join_item(App *app,RFMediaTable table,RFMediaRow *r)
{
  if (!r->entry.label.item.id[0]) return;
  RFMediaRow related;
  if (rf_media_store_get(app->media_store,RF_MEDIA_ITEMS,&r->entry.label.item,&related)!=RF_MEDIA_OK) return;
  if (!r->entry.label.title[0]) strcpy(r->entry.label.title,related.entry.label.title);
  strcpy(r->entry.label.channel,related.entry.label.channel);
  r->entry.label.artwork=related.entry.label.artwork;
  r->entry.duration_ms=related.entry.duration_ms;
  r->entry.bookmark_ms=related.entry.bookmark_ms;
  strcpy(r->entry.viewing_basis,related.entry.viewing_basis);
  r->viewed=related.viewed;
  r->published_ms=related.published_ms;
  r->rec_copy=related.rec_copy;
  if (table!=RF_MEDIA_OCCURRENCES) r->source=related.source;
  if (table!=RF_MEDIA_HISTORY) r->completed=related.completed;
}
// @relation(RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-030, scope=range_end)

static void media_rows_read(App *app,Pane *p,RFMediaPane *v)
{
  v->count=0;
  v->object=0;
  v->next=(RFMediaCursor){0};
  if (v->resolved!=RF_MEDIA_OK && v->resolved!=RF_MEDIA_OFFLINE) {
    media_info(v,v->resolved==RF_MEDIA_PENDING ? "Resolving selection…" : "Media unavailable",
      v->resolved==RF_MEDIA_PENDING ? NULL : media_error(v->resolved));
    return;
  }
  if (!app->media_store) { media_info(v,"Media catalog unavailable",media_connection(app)); return; }
  int denied=app->media_status.access==RF_ACCESS_REJECTED;
  if (denied && v->table!=RF_MEDIA_DEVICE_COPIES && v->table!=RF_MEDIA_DEVICE_JOBS && v->table!=RF_MEDIA_ITEMS)
    return;
  RFMediaResult result=RF_MEDIA_OK;
  RFMediaQuery q={.table=v->table};
  int playlist=p->media_route==LINK_REC_PLAYLIST;
  RFMediaKey key=v->key;
  // @relation(RF-SW-MEDIA-HELM-006, scope=range_start, role=Implementation)
  if (p->media_route==LINK_REC_OCCURRENCE) {
    RFMediaRow *member=&v->rows[0];
    result=denied ? RF_MEDIA_DENIED :
      rf_media_store_get(app->media_store,RF_MEDIA_OCCURRENCES,&v->occurrence,member);
    if (result==RF_MEDIA_OK && (!rf_media_ui_key_equal(&member->playlist,&v->playlist) ||
        !member->entry.label.item.id[0])) result=RF_MEDIA_MISSING;
    if (result!=RF_MEDIA_OK) {
      media_info(v,"Media unavailable",media_error(result));
      return;
    }
    key=member->entry.label.item;
  }
  // @relation(RF-SW-MEDIA-HELM-006, scope=range_end)
  if (key.id[0]) {
    result=denied && v->table==RF_MEDIA_ITEMS ? RF_MEDIA_MISSING :
      rf_media_store_get(app->media_store,v->table,&key,&v->rows[0]);
    if (v->table==RF_MEDIA_ITEMS) {
      /* Local copy rows outlive catalog rows. Exact-copy actions may be
       * advertised on the copy rows, not the remote item projection. */
      RFMediaRow *item=&v->rows[0], *copy=&v->rows[1];
      if (result==RF_MEDIA_MISSING && p->media_route!=LINK_REC_OCCURRENCE)
        result=rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&key,item);
      if (result==RF_MEDIA_OK) {
        if (item->rec_copy.revision[0] && rf_media_store_get(app->media_store,RF_MEDIA_REC_COPIES,&key,copy)==RF_MEDIA_OK)
          item->actions|=copy->actions & RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_REMOVE);
        if (item->device_playable && rf_media_store_get(app->media_store,RF_MEDIA_DEVICE_COPIES,&key,copy)==RF_MEDIA_OK)
          item->actions|=copy->actions & RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_REMOVE);
      }
    }
    if (result!=RF_MEDIA_OK) {
      media_info(v,"Media unavailable",media_error(result));
      return;
    }
    v->count=1;
    v->object=1;
    if (!playlist) {
      if (v->table==RF_MEDIA_HISTORY || v->table==RF_MEDIA_REC_JOBS) media_join_item(app,v->table,&v->rows[0]);
      return;
    }
    q.table=RF_MEDIA_OCCURRENCES;
    q.parent=v->key;
  }
  RFMediaCursor end={0};
  size_t n=0, base=(size_t)v->object;
  result=rf_media_store_page(app->media_store,&q,v->after.key.id[0] ? &v->after : NULL,
    v->rows+base,MEDIA_PAGE,&n,&end);
  if (result!=RF_MEDIA_OK) { media_info(v,"Could not read more media",media_error(result)); return; }
  v->count=base+n;
  if (n==MEDIA_PAGE) v->next=end;
  if (q.table==RF_MEDIA_OCCURRENCES || q.table==RF_MEDIA_HISTORY || q.table==RF_MEDIA_REC_JOBS) {
    for (size_t i=base;i<v->count;i++) media_join_item(app,q.table,&v->rows[i]);
  }
}

static int media_local_ready(const App *app)
{
  return !app->media_worker || app->media_status.device_ready;
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-030, scope=range_start, role=Implementation)
static int media_sync_read(App *app,RFMediaPane *v)
{
  memset(&v->rows[MEDIA_SYNC_ROW],0,sizeof v->rows[MEDIA_SYNC_ROW]);
  return app->media_store && app->media_status.access!=RF_ACCESS_REJECTED && rf_media_store_get(app->media_store,RF_MEDIA_SYNC,&RF_MEDIA_SYNC_KEY,
    &v->rows[MEDIA_SYNC_ROW])==RF_MEDIA_OK;
}

static void media_show_sync(RFMediaPane *v)
{
  const RFMediaRow *s=&v->rows[MEDIA_SYNC_ROW];
  static const char *const reasons[]={
    NULL,"Missing credentials","Invalid credentials","Expired credentials","Rejected credentials",
    "Extractor missing","Extraction failed","Provider throttled","Network failure","Incomplete provider pagination"
  };
  media_info(v,s->refresh==RF_MEDIA_REFRESH_UNKNOWN ? "Never synchronized" : media_refresh(s->refresh),
    reasons[s->sync_failure]);
  char stamp[64]="";
  media_date(stamp,sizeof stamp,s->refreshed_ms,1);
  if (*stamp) media_info(v,"Last successful sync",stamp);
  stamp[0]=0;
  media_date(stamp,sizeof stamp,s->next_eligible_ms,1);
  if (*stamp) media_info(v,"Next sync eligible",stamp);
}
// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-021, scope=range_start, role=Implementation)
static void media_show_record(App *app,RFMediaPane *v,RFMediaTable table,int i,int selectable)
{
  const RFMediaRow *r=&v->rows[i];
  char detail[256]="",stamp[64]="",duration[32];
  media_time(duration,sizeof duration,r->entry.duration_ms>0 ? r->entry.duration_ms : -1);
  switch (table) {
    case RF_MEDIA_PLAYLISTS:
      if (media_local_ready(app)) snprintf(detail,sizeof detail,"%" PRIu64 " entries · %" PRIu64 " on REC · %" PRIu64 " playable",
        r->entry_count,r->rec_count,r->device_count);
      else snprintf(detail,sizeof detail,"%" PRIu64 " entries · %" PRIu64 " on REC · Checking device",
        r->entry_count,r->rec_count);
      break;
    case RF_MEDIA_REC_JOBS: {
      char progress[128];
      media_job_progress(progress,sizeof progress,r);
      snprintf(detail,sizeof detail,"%s · %s",media_job(r->state),progress);
      break;
    }
    case RF_MEDIA_DEVICE_JOBS:
      snprintf(detail,sizeof detail,"REC: %s · Device: %s",media_job(r->acquisition),media_device_stage(r));
      break;
    case RF_MEDIA_REC_COPIES: case RF_MEDIA_DEVICE_COPIES:
      snprintf(detail,sizeof detail,"%s · %" PRIu64 " B",table==RF_MEDIA_REC_COPIES ? "On REC" :
        !media_local_ready(app) ? "Checking device" :
        r->device_playable ? "On This Device" : "Not playable on This Device",
        table==RF_MEDIA_REC_COPIES ? r->rec_copy.bytes : r->entry.copy.bytes);
      break;
    case RF_MEDIA_HISTORY:
      media_date(stamp,sizeof stamp,r->activity_ms,1);
      snprintf(detail,sizeof detail,"%s%s%s · %s",stamp,*stamp ? " · " : "",r->completed ? "Completed" : "Viewed",
        !media_local_ready(app) ? "Checking device" : !rf_media_ui_playable(r) ? "No device copy" : r->entry.bookmark_ms>0 ? "Resumable" : "On This Device");
      break;
    default:
      sqlite3_snprintf(sizeof detail,detail,"%!.32s%s%s · %s",r->entry.label.channel,
        *r->entry.label.channel ? " · " : "",duration,!media_local_ready(app) ? "Checking device" : r->device_playable ? "On This Device" :
        r->rec_copy.revision[0] ? "On REC" : r->source==RF_MEDIA_UNAVAILABLE ? "Source unavailable" : "Not downloaded");
      break;
  }
  media_line(v,selectable ? MV_ROW : MV_INFO,i,i,media_title(r),detail);
  if (table==RF_MEDIA_PLAYLISTS)
    media_info(v,media_playlist_kind(r->playlist_kind),media_refresh(r->refresh));
}
// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-021, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_start, role=Implementation)
static void media_job_link(RFMediaPane *v,RFMediaTable table,int index)
{
  const RFMediaRow *job=&v->rows[index];
  char title[96],progress[128]="";
  int rec=table==RF_MEDIA_REC_JOBS;
  snprintf(title,sizeof title,"%s job · %s",rec ? "REC" : "This Device",
    rec ? media_job(job->state) : media_device_stage(job));
  if (rec || job->total_known) media_job_progress(progress,sizeof progress,job);
  media_line(v,MV_JOB,table,index,title,progress);
}

static unsigned media_item_jobs(App *app,RFMediaPane *v)
{
  RFMediaRow *item=&v->rows[0];
  RFMediaRow *rec=&v->rows[MEDIA_REC_JOB_ROW], *device=&v->rows[MEDIA_DEVICE_JOB_ROW];
  unsigned hide=0;
  if (app->media_status.access!=RF_ACCESS_REJECTED && rf_media_store_item_job(app->media_store,RF_MEDIA_REC_JOBS,&item->key,1,rec)==RF_MEDIA_OK) {
    media_job_link(v,RF_MEDIA_REC_JOBS,MEDIA_REC_JOB_ROW);
    item->actions|=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_DOWNLOAD); /* can join without another REC write */
    hide|=RF_MEDIA_ACTION_BIT(RF_MEDIA_ACQUIRE);
  } else if (app->media_status.access!=RF_ACCESS_REJECTED && rf_media_store_item_job(app->media_store,RF_MEDIA_REC_JOBS,&item->key,0,rec)==RF_MEDIA_OK) {
    media_job_link(v,RF_MEDIA_REC_JOBS,MEDIA_REC_JOB_ROW);
    if (rec->state==RF_MEDIA_JOB_FAILED || rec->state==RF_MEDIA_JOB_CANCELLED)
      hide|=RF_MEDIA_ACTION_BIT(RF_MEDIA_ACQUIRE);
  }
  if (media_local_ready(app) &&
      rf_media_store_item_job(app->media_store,RF_MEDIA_DEVICE_JOBS,&item->key,0,device)==RF_MEDIA_OK &&
      device->state!=RF_MEDIA_JOB_CANCELLED) {
    media_job_link(v,RF_MEDIA_DEVICE_JOBS,MEDIA_DEVICE_JOB_ROW);
    if (device->state!=RF_MEDIA_JOB_COMPLETE) hide|=RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_DOWNLOAD);
  }
  return hide;
}
// @relation(RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_end)

static void media_show_item(App *app,RFMediaPane *v,RFMediaTable table)
{
  RFMediaRow *r=&v->rows[0];
  media_show_record(app,v,table,0,0);
  if (table==RF_MEDIA_ITEMS || table==RF_MEDIA_HISTORY) {
    char stamp[32]="",position[32],viewed[96];
    media_date(stamp,sizeof stamp,r->published_ms,0);
    if (*stamp) media_info(v,"Published",stamp);
    if (table==RF_MEDIA_HISTORY) {
      stamp[0]=0;
      media_date(stamp,sizeof stamp,r->activity_ms,1);
      if (*stamp) media_info(v,"Played",stamp);
    }
    media_time(position,sizeof position,r->entry.bookmark_ms);
    snprintf(viewed,sizeof viewed,"%s%s%s",r->completed ? "Completed" : r->viewed || table==RF_MEDIA_HISTORY ?
      "Viewed" : "Not viewed",r->entry.bookmark_ms>0 ? " · Resume at " : "",r->entry.bookmark_ms>0 ? position : "");
    media_info(v,viewed,NULL);
    media_info(v,r->source==RF_MEDIA_AVAILABLE ? "Source available" :
      r->source==RF_MEDIA_UNAVAILABLE ? "Source unavailable" : "Source availability unknown",
      !media_local_ready(app) ? "Checking local files" :
      r->rec_copy.revision[0] ? (r->device_playable ? "On REC · On This Device" : "On REC · No device copy") :
        r->device_playable ? "No REC copy · On This Device" : "No REC or device copy");
  }
  const char *failure=media_job_failure(r);
  if (failure) media_info(v,failure,NULL);
  if (rf_media_ui_playable(r) && app->media_session && media_local_ready(app)) {
    media_line(v,MV_PLAY,0,0,table==RF_MEDIA_HISTORY || r->completed || r->viewed ? "Replay from start" : "Play from start",NULL);
    if (r->entry.bookmark_ms>0) media_line(v,MV_RESUME,0,0,"Resume from bookmark",NULL);
  }
  if (v->playlist.id[0] && v->occurrence.id[0] && rf_media_ui_playable(r) && app->media_session && media_local_ready(app))
    media_line(v,MV_QUEUE,0,0,"Play downloaded playlist from here",NULL);
  if (table==RF_MEDIA_DEVICE_JOBS) {
    char progress[128];
    RFMediaRow *rec=&v->rows[1];
    if (app->media_status.access!=RF_ACCESS_REJECTED && !r->entry.copy.revision[0] && r->job.id[0] &&
        rf_media_store_get(app->media_store,RF_MEDIA_REC_JOBS,&r->job,rec)==RF_MEDIA_OK) {
      media_info(v,"REC acquisition",media_job(rec->state));
      media_job_progress(progress,sizeof progress,rec);
      media_info(v,"REC progress",progress);
      const char *reason=media_job_failure(rec);
      if (reason) media_info(v,reason,NULL);
      media_job_link(v,RF_MEDIA_REC_JOBS,1);
    } else media_info(v,"REC acquisition",r->entry.copy.revision[0] ? "Ready" : media_job(r->acquisition));
    media_info(v,"This Device transfer",media_device_stage(r));
    if (r->total_known || r->total_bytes) {
      media_job_progress(progress,sizeof progress,r);
      media_info(v,"Device progress",progress);
    }
  }
  if ((table==RF_MEDIA_HISTORY || table==RF_MEDIA_REC_JOBS || table==RF_MEDIA_DEVICE_JOBS) && r->entry.label.item.id[0])
    media_line(v,MV_ROUTE,LINK_REC_VIDEO,0,"Open video",NULL);
  unsigned hide=table==RF_MEDIA_ITEMS ? media_item_jobs(app,v) : 0;
  for (int i=RF_MEDIA_ACQUIRE;i<=RF_MEDIA_HISTORY_REMOVE;i++) {
    if (!(hide&RF_MEDIA_ACTION_BIT(i))) media_action(app,v,table,0,(RFMediaAction)i);
  }
}

// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static void media_show_now(App *app,RFMediaPane *v)
{
  RFMediaSessionView current={0};
  if (app->media_session) rf_media_session_view(app->media_session,&current);
  const RFMediaEntry *e=current.entry;
  if (!e) {
    media_info(v,"Nothing playing",app->media_player_error<0 ? media_error(app->media_player_error) : NULL);
    if (current.checkpoint_error<0) media_info(v,"Could not save playback yet","Retrying · Keep HELM open");
    return;
  }
  v->rows[0].entry.label=e->label;
  v->count=1;
  char position[32],remaining[32],line[128];
  media_time(position,sizeof position,current.position_ms);
  int64_t left=current.duration_ms>=0 && current.position_ms>=0 ?
    (current.duration_ms>current.position_ms ? current.duration_ms-current.position_ms : 0) : -1;
  media_time(remaining,sizeof remaining,left);
  if (current.podcast) sqlite3_snprintf(sizeof line,line,"%s%s%!.27s",media_playback(current.state),
    e->label.channel[0] ? " · " : "",e->label.channel);
  else snprintf(line,sizeof line,"%s · %zu of %zu",media_playback(current.state),current.index+1,current.count);
  media_line(v,MV_INFO,0,0,e->label.title[0] ? e->label.title : current.podcast ? "Untitled episode" : "Untitled media",line);
  if (current.state==RF_MEDIA_SESSION_FAILED) media_info(v,
    current.error==RF_MEDIA_DENIED ? "Playback needs a user action" : media_error(current.error),"Retry explicitly or stop");
  else if (current.error==RF_MEDIA_DENIED && current.state==RF_MEDIA_SESSION_PAUSED &&
      (current.podcast || app->media_observation>=0))
    media_info(v,"Playback needs a user action","Tap Play to start");
  else if (current.error<0 && current.error!=(current.podcast ? current.checkpoint_error : app->media_observation))
    media_info(v,"Playback command not applied",media_error(current.error));
  if (current.podcast && current.checkpoint_error<0)
    media_info(v,"Could not save playback yet","Retrying · Keep HELM open");
  if (!current.podcast && app->media_observation<0)
    media_info(v,"REC progress not accepted",media_error(app->media_observation));
  snprintf(line,sizeof line,"Elapsed %s · Remaining %s · %gx",position,remaining,current.rate);
  media_line(v,current.can_seek ? MV_SEEK : MV_INFO,0,-1,line,NULL);
  if (current.state!=RF_MEDIA_LOADING)
    media_line(v,MV_TRANSPORT,current.state==RF_MEDIA_PLAYING ? RF_MEDIA_PAUSE : RF_MEDIA_PLAY,-1,
      current.state==RF_MEDIA_PLAYING ? "Pause" : current.state==RF_MEDIA_SESSION_COMPLETE ? "Replay" :
      current.state==RF_MEDIA_SESSION_FAILED ? "Retry playback" :
      current.podcast && current.position_ms>0 && current.error!=RF_MEDIA_DENIED ? "Resume" : "Play",NULL);
  if (current.state==RF_MEDIA_SESSION_INTERRUPTED) media_line(v,MV_TRANSPORT,RF_MEDIA_PAUSE,-1,"Stay paused",NULL);
  media_line(v,MV_TRANSPORT,RF_MEDIA_STOP,-1,"Stop",NULL);
  if (current.can_prev) media_line(v,MV_TRANSPORT,RF_MEDIA_PREV,-1,current.podcast ? "Back 15 seconds" :
    current.duration_ms>480000 ? "Back 30 seconds" : "Previous / restart",NULL);
  if (current.can_next) media_line(v,MV_TRANSPORT,RF_MEDIA_NEXT,-1,current.podcast ? "Forward 30 seconds" :
    current.duration_ms>480000 ? "Forward 60 seconds" : "Next",NULL);
  if (current.state!=RF_MEDIA_LOADING && current.state!=RF_MEDIA_SESSION_COMPLETE && current.state!=RF_MEDIA_SESSION_FAILED) {
    media_line(v,MV_TRANSPORT,RF_MEDIA_RATE,-1,"Change speed",current.podcast ? "0.5× to 3×" : "0.75× → 1× → 1.25× → 1.5× → 2×");
    if (!current.podcast && !strncmp(e->copy.mime,"video/",6)) {
      media_line(v,MV_TRANSPORT,RF_MEDIA_AUDIO_ONLY,-1,current.audio_only ? "Show video" : "Audio Only",NULL);
      if (!current.audio_only) {
        media_line(v,MV_TRANSPORT,RF_MEDIA_FILL,-1,current.fill ? "Aspect Fit" : "Aspect Fill",NULL);
        media_line(v,MV_TRANSPORT,RF_MEDIA_FULLSCREEN,-1,current.fullscreen ? "Exit full screen" : "Full screen",NULL);
      }
    }
  }
}
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-023, RF-SW-HELM-POD-003, scope=range_end)

static void media_prepare(App *app)
{
  Pane *p=app->pane;
  RFMediaPane *v=p->media;
  if (!v && p->media_route==LINK_REC) {
    p->media=v=calloc(1,sizeof *v);
    if (v) v->resolved=RF_MEDIA_OK;
  }
  if (!v) { p->count=0; p->notice="Media view unavailable"; return; }
  if ((!v->valid || v->revision!=app->media_status.revision) && !p->down) {
    v->valid=1; v->revision=app->media_status.revision;
    v->n=0;
    if (p->media_route==LINK_REC) {
      for (size_t i=0;i<SDL_arraysize(media_menu);i++) media_line(v,MV_ROUTE,media_menu[i].route,-1,media_menu[i].title,NULL);
    } else if (p->media_route==LINK_REC_NOW) media_show_now(app,v);
    else if (p->media_route==LINK_REC_DOWNLOADS && v->table==RF_MEDIA_ITEMS) {
      char usage[160];
      snprintf(usage,sizeof usage,"%" PRIu64 " B saved · %" PRIu64 " B partial",
        app->media_status.usage.committed,app->media_status.usage.partial);
      media_info(v,"This Device storage",app->media_worker ? usage : "Usage unavailable");
      for (size_t i=0;i<SDL_arraysize(media_downloads);i++)
        media_line(v,MV_TABLE,media_downloads[i].table,-1,media_downloads[i].title,NULL);
    } else {
      if (p->media_route==LINK_REC_YOUTUBE || app->media_status.access==RF_ACCESS_REJECTED ||
          (app->media_worker && app->media_status.connection!=RF_MEDIA_CURRENT))
        media_info(v,media_connection(app),app->media_status.error<0 ? media_error(app->media_status.error) : NULL);
      if (p->media_route==LINK_REC_YOUTUBE || p->media_route==LINK_REC_PLAYLIST) {
        if (media_sync_read(app,v)) media_show_sync(v);
        if (p->media_route==LINK_REC_YOUTUBE) media_action(app,v,RF_MEDIA_PLAYLISTS,-1,RF_MEDIA_REFRESH);
      }
      media_rows_read(app,p,v);
      if (v->object && p->media_route!=LINK_REC_PLAYLIST) media_show_item(app,v,v->table);
      else {
        if (v->object) {
          media_show_record(app,v,RF_MEDIA_PLAYLISTS,0,0);
          if (app->media_session && media_local_ready(app)) {
            if (v->rows[0].device_count) media_line(v,MV_QUEUE,0,0,"Play downloaded entries",NULL);
            else media_info(v,"No playable entries on This Device",NULL);
          }
          media_action(app,v,RF_MEDIA_PLAYLISTS,0,RF_MEDIA_ACQUIRE_PLAYLIST);
          if (v->count==1 && !v->after.key.id[0]) media_info(v,
            v->rows[0].refresh==RF_MEDIA_REFRESH_CURRENT ? "Empty playlist" : "No confirmed entries",NULL);
        } else if (!v->count && !v->key.id[0] && !v->occurrence.id[0] && app->media_status.access!=RF_ACCESS_REJECTED) media_info(v,v->after.key.id[0] ? "End of list" :
          (app->media_status.connection==RF_MEDIA_CURRENT || v->table==RF_MEDIA_DEVICE_COPIES ||
           v->table==RF_MEDIA_DEVICE_JOBS) ? "Nothing here" : "No cached results",NULL);
        if (v->table==RF_MEDIA_HISTORY && !v->key.id[0] && media_sync_read(app,v))
          media_action(app,v,v->table,MEDIA_SYNC_ROW,RF_MEDIA_HISTORY_CLEAR);
        if (v->after.key.id[0]) media_line(v,MV_FIRST,0,-1,"First page",NULL);
        RFMediaTable table=v->object ? RF_MEDIA_OCCURRENCES : v->table;
        for (size_t i=(size_t)v->object;i<v->count;i++) media_show_record(app,v,table,(int)i,
          table!=RF_MEDIA_OCCURRENCES || v->rows[i].entry.label.item.id[0]);
        if (v->next.key.id[0]) media_line(v,MV_MORE,0,-1,"Next page",NULL);
      }
    }
    p->count=v->n;
  }
  RFRange visible=rf_list_range(&p->lv,list_height(app),pane_row_height(p),(size_t)p->count);
  for (size_t i=visible.first;i<visible.end && i<(size_t)v->n;i++) {
    int source=v->lines[i].source;
    if (source>=0 && (v->lines[i].kind==MV_ROW || v->lines[i].kind==MV_INFO)) media_art_request(app,&v->rows[source].entry.label.artwork);
  }
}

static void media_draw(App *app,Pane *p,int row,int x,int y,int width,RFState state)
{
  const RFMediaPane *v=p->media;
  if (!v || row<0 || row>=v->n) return;
  const RFMediaLine *line=&v->lines[row];
  SDL_Rect box={x,y,width,RF_CELL_HEIGHT};
  RFCell cell={.style=line->sub[0] ? RF_CELL_SUBTITLE : RF_CELL_STANDARD,.title=line->title,.subtitle=line->sub,
    .accessory=line->kind!=MV_INFO && line->kind!=MV_SEEK ? CELL_DISCLOSE : 0};
  if (line->source>=0 && (line->kind==MV_INFO || line->kind==MV_ROW)) {
    const RFMediaRow *r=&v->rows[line->source];
    cell.image=CELL_SYMBOL;
    cell.icon=RF_ICON_FOLDER;
    const Pane *child=cell_destination(app,p);
    if (child && child->media) {
      const RFMediaPane *selected=child->media;
      cell.selected=selected->occurrence.id[0] ? rf_media_ui_key_equal(&selected->occurrence,&r->key) :
        selected->key.id[0] && rf_media_ui_key_equal(&selected->key,&r->key);
    } else cell.selected=v->object && line->source==0;
    const RFMediaKey *key=&r->entry.label.artwork;
    if (key->id[0]) for (size_t i=0;i<SDL_arraysize(app->media_art);i++) {
      if (app->media_art[i].texture && rf_media_ui_key_equal(&app->media_art[i].key,key)) {
        cell.image=CELL_RASTER;
        cell.texture=app->media_art[i].texture;
        break;
      }
    }
  }
  rf_cell_draw(&app->ui,box,cell,line->kind==MV_INFO ? RF_STATE_NORMAL : state);
  if (line->kind==MV_SEEK) {
    int64_t pos=p->pressed==ELEM_MEDIA_SEEK && v->scrub ? v->scrub_ms : app->media_time;
    int w=width-28;
    if (w>0 && app->media_duration>0) {
      int filled=(int)(w*fmin(1.,fmax(0.,(double)pos/app->media_duration)));
      rf_fill(app->renderer,(SDL_Rect){x+14,y+RF_CELL_HEIGHT-10,w,4},app->theme->edge);
      rf_fill(app->renderer,(SDL_Rect){x+14,y+RF_CELL_HEIGHT-10,filled,4},app->theme->brass);
    }
  }
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static void media_indicator(App *app,RFControls *pass)
{
  if (!media_bar_height(app)) return;
  RFMediaSessionView v={0};
  char title[256];
  if (app->media_session) rf_media_session_view(app->media_session,&v);
  if (!v.entry) return;
  const char *label=v.entry->label.title[0] ? v.entry->label.title : "Now Playing";
  if (v.podcast) {
    char position[32],duration[32];
    media_time(position,sizeof position,v.position_ms);
    media_time(duration,sizeof duration,v.duration_ms);
    sqlite3_snprintf(sizeof title,title,"%s · %s/%s · %!.27s",media_playback(v.state),position,duration,label);
  } else sqlite3_snprintf(sizeof title,title,"%s · %!.43s",media_playback(v.state),label);
  int y=app->pane->screen==HOME ? (app->height<560 ? 65 : 100) : NAV_BAR_H;
  rf_button(pass,ELEM_MEDIA_NOW,(SDL_Rect){12,y+2,app->width-24,30},title);
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

static void media_send(App *app,RFMediaPane *v,RFMediaLine line)
{
  if (app->media_ticket) { media_notice(app,"Waiting for media command acceptance"); return; }
  RFMediaAction action=(RFMediaAction)line.value;
  RFMediaRequest request;
  const RFMediaRow *row=line.source>=0 ? &v->rows[line.source] : NULL;
  if (!app->media_worker || app->media_closing ||
      !rf_media_ui_request(&request,rf_media_worker_status(app->media_worker).access,v->table,row,action)) {
    media_notice(app,"Media action unavailable"); return;
  }
  int confirm=action==RF_MEDIA_REC_REMOVE || action==RF_MEDIA_DEVICE_REMOVE ||
    action==RF_MEDIA_HISTORY_CLEAR || action==RF_MEDIA_HISTORY_REMOVE || media_reclaims_unusable(row,action);
  if (confirm && v->armed!=(int)action+1) { v->armed=(int)action+1; v->valid=0; app->dirty=1; return; }
  v->armed=0;
  uint64_t ticket=0;
  RFMediaResult result=rf_media_worker_post(app->media_worker,&request,&ticket);
  if (result==RF_MEDIA_PENDING && ticket) app->media_ticket=ticket;
  media_invalidate(app);
  media_notice(app,result==RF_MEDIA_OK ? "Media command accepted" : media_error(result));
}

// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-015, RF-SW-MEDIA-HELM-021, scope=range_start, role=Implementation)
static void media_play(App *app,RFMediaPane *v,RFMediaLine line)
{
  if (!app->media_session || !media_local_ready(app)) { media_notice(app,"Local playback unavailable"); return; }
  RFMediaEntry *queue=NULL;
  size_t count=1, start=0;
  const RFMediaEntry *entries=&v->rows[0].entry;
  int playlist=line.kind==MV_QUEUE;
  if (playlist) {
    const RFMediaKey *key=v->playlist.id[0] ? &v->playlist : &v->key;
    RFMediaResult result=rf_media_store_queue(app->media_store,key,&queue,&count);
    if (result!=RF_MEDIA_OK) {
      media_notice(app,result==RF_MEDIA_EMPTY ? "No playable entries on This Device" : media_error(result));
      return;
    }
    entries=queue;
    start=rf_media_ui_start_index(entries,count,v->occurrence.id[0] ? &v->occurrence : NULL);
  } else if (!rf_media_ui_playable(&v->rows[0])) {
    media_notice(app,"No playable copy on This Device"); return;
  }
  /* The session copies entries before returning. Selection alone never starts it. */
  RFMediaResult result=start<count ? rf_media_session_start(app->media_session,entries,count,start,line.kind!=MV_PLAY) : RF_MEDIA_MISSING;
  if (queue) rf_media_store_queue_free(queue);
  media_invalidate(app);
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  if (result==RF_MEDIA_OK || result==RF_MEDIA_PENDING || current.state==RF_MEDIA_SESSION_FAILED)
    (void)media_open(app,LINK_REC_NOW,NULL,RF_MEDIA_ITEMS,NULL,NULL);
  else media_notice(app,media_error(result));
}
// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-015, RF-SW-MEDIA-HELM-021, scope=range_end)

static void media_command(App *app,RFMediaCommand command)
{
  if (!app->media_session) return;
  RFMediaResult result=rf_media_session_command(app->media_session,&command);
  if (result==RF_MEDIA_UNSUPPORTED && command.kind==RF_MEDIA_RATE && command.rate>2.) {
    RFMediaSessionView current;
    rf_media_session_view(app->media_session,&current);
    if (current.podcast) {
      /* Some engines top out at 2×. Wrap only on an explicit capability
       * rejection, and let the player acknowledge the new selection. */
      command.rate=.5;
      result=rf_media_session_command(app->media_session,&command);
    }
  }
  media_invalidate(app);
  if (result!=RF_MEDIA_OK && result!=RF_MEDIA_PENDING) media_notice(app,media_error(result));
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static void podcast_play(App *app,const char *id)
{
  if (!app->media_session) { media_notice(app,"Podcast playback unavailable"); return; }
  RFMediaSessionView v;
  rf_media_session_view(app->media_session,&v);
  if (v.podcast && v.entry && !strcmp(v.entry->label.item.id,id)) {
    if (v.state==RF_MEDIA_SESSION_PAUSED || v.state==RF_MEDIA_SESSION_FAILED || v.state==RF_MEDIA_SESSION_COMPLETE)
      media_command(app,(RFMediaCommand){.kind=RF_MEDIA_PLAY});
  } else {
    RFMediaEntry entry;
    RFMediaResult result=rf_podcast_player_entry(&app->store,id,&entry);
    if (result!=RF_MEDIA_OK) { media_notice(app,"Episode unavailable"); return; }
    result=rf_media_session_podcast_start(app->media_session,&entry);
    rf_media_session_view(app->media_session,&v);
    if (result!=RF_MEDIA_OK && !(v.podcast && v.state==RF_MEDIA_SESSION_FAILED &&
        v.entry && !strcmp(v.entry->label.item.id,id))) {
      media_notice(app,media_error(result));
      return;
    }
  }
  media_invalidate(app);
  (void)media_open(app,LINK_REC_NOW,NULL,RF_MEDIA_ITEMS,NULL,NULL);
}

static RFMediaResult media_podcast_prepare(void *context,const RFMediaEntry *e,RFMediaCopy *out,int request)
{
  App *app=context;
  if (podcast_rejected(app)) return RF_MEDIA_DENIED;
  const char *id=e->label.item.id;
  int copied=rf_podcast_copy(&app->store,id,out);
  if (copied==1) return RF_MEDIA_OK;
  if (request) {
    /* The worker sends the explicit Play intent. Automatic or manual
     * downloads use the retained-audio endpoint instead. */
    return rf_podcast_request(&app->store,id,1) ? RF_MEDIA_PENDING : RF_MEDIA_MISSING;
  }
  return copied<0 ? RF_MEDIA_MISSING : RF_MEDIA_PENDING;
}

static RFMediaResult media_podcast_next(void *context,const char *id,RFMediaEntry *out)
{
  App *app=context;
  return rf_podcast_player_next(&app->store,id,out);
}

static void media_podcast_pin(void *context,const char *id)
{
  App *app=context;
  rf_podcast_pin(&app->store,id);
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

static void media_transport(App *app,RFMediaCommandKind kind)
{
  if (!app->media_session) return;
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  if (!current.entry) return;
  RFMediaCommand c={.kind=kind};
  switch (kind) {
    case RF_MEDIA_RATE:
      if (current.podcast) c.rate=current.rate<3. ? (floor(current.rate*4)+1)/4 : .5;
      else c.rate=current.rate<1. ? 1. : current.rate<1.25 ? 1.25 :
        current.rate<1.5 ? 1.5 : current.rate<2. ? 2. : 0.75;
      break;
    case RF_MEDIA_AUDIO_ONLY: c.enabled=!current.audio_only; break;
    case RF_MEDIA_FILL: c.enabled=!current.fill; break;
    case RF_MEDIA_FULLSCREEN: c.enabled=!current.fullscreen; break;
    default: break;
  }
  media_command(app,c);
}

static int media_hit_seek(App *app,int x,int y)
{
  const Pane *p=app->pane;
  const RFMediaPane *v=p->media;
  if (p->media_route!=LINK_REC_NOW || !v || !app->media_session || app->slide ||
      x<14 || x>=app->width-14 || y<list_top(app) || y>=footer_top(app)) return 0;
  int row=(int)floor((y-list_top(app)+p->lv.pos)/RF_CELL_HEIGHT);
  return row>=0 && row<v->n && v->lines[row].kind==MV_SEEK;
}

static void media_scrub(App *app,int x,int commit)
{
  RFMediaPane *v=app->pane->media;
  if (!v || !app->media_session) return;
  RFMediaSessionView current={0};
  rf_media_session_view(app->media_session,&current);
  if (!current.entry || !current.can_seek) { v->scrub=0; return; }
  if (!v->scrub) {
    v->scrub_item=current.entry->label.item;
    v->scrub_occurrence=current.entry->occurrence;
    v->scrub_index=current.index;
    v->scrub=1;
  }
  v->scrub_ms=rf_media_ui_seek(current.duration_ms,x-14,app->width-28);
  app->dirty=1;
  if (!commit) return;
  v->scrub=0;
  if (v->scrub_ms>=0 && v->scrub_index==current.index &&
      rf_media_ui_key_equal(&v->scrub_item,&current.entry->label.item) &&
      rf_media_ui_key_equal(&v->scrub_occurrence,&current.entry->occurrence))
    media_command(app,(RFMediaCommand){.kind=RF_MEDIA_SEEK,.position_ms=v->scrub_ms});
}

static void media_activate(App *app,int id)
{
  Pane *p=app->pane;
  RFMediaPane *v=p->media;
  int i=id-ELEM_ROWS;
  if (!v || i<0 || i>=v->n) return;
  RFMediaLine line=v->lines[i];
  if (line.kind!=MV_ACTION || v->armed!=line.value+1) { v->armed=0; v->valid=0; app->dirty=1; }
  const RFMediaRow *row=line.source>=0 ? &v->rows[line.source] : NULL;
  switch (line.kind) {
    case MV_ROUTE:
      (void)media_open(app,(RFDestination)line.value,row ? &row->entry.label.item : NULL,
        line.value==LINK_REC_YOUTUBE ? RF_MEDIA_PLAYLISTS : line.value==LINK_REC_HISTORY ? RF_MEDIA_HISTORY : RF_MEDIA_ITEMS,NULL,NULL);
      break;
    case MV_TABLE: (void)media_open(app,LINK_REC_DOWNLOADS,NULL,(RFMediaTable)line.value,NULL,NULL); break;
    case MV_JOB:
      if (row) (void)media_open(app,LINK_REC_DOWNLOADS,&row->key,(RFMediaTable)line.value,NULL,NULL);
      break;
    case MV_ROW:
      if (!row) break;
      if (p->media_route==LINK_REC_PLAYLIST) {
        (void)media_open(app,LINK_REC_OCCURRENCE,NULL,RF_MEDIA_ITEMS,&v->key,&row->key);
      } else if (v->table==RF_MEDIA_PLAYLISTS) {
        (void)media_open(app,LINK_REC_PLAYLIST,&row->key,RF_MEDIA_PLAYLISTS,NULL,NULL);
      } else if (v->table==RF_MEDIA_REC_COPIES || v->table==RF_MEDIA_DEVICE_COPIES) {
        (void)media_open(app,LINK_REC_VIDEO,&row->key,RF_MEDIA_ITEMS,NULL,NULL);
      } else (void)media_open(app,p->media_route,&row->key,v->table,NULL,NULL);
      break;
    case MV_FIRST: v->after=(RFMediaCursor){0}; rf_list_reset(&p->lv); break;
    case MV_MORE: v->after=v->next; rf_list_reset(&p->lv); break;
    case MV_ACTION: media_send(app,v,line); break;
    case MV_QUEUE: case MV_PLAY: case MV_RESUME: media_play(app,v,line); break;
    case MV_TRANSPORT: media_transport(app,(RFMediaCommandKind)line.value); break;
    default: break;
  }
}

// @relation(RF-SW-MEDIA-HELM-019, RF-SW-MEDIA-HELM-024, RF-SW-MEDIA-HELM-027, RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static RFMediaResult media_observe(void *context,const RFMediaObservation *observation)
{
  App *app=context;
  if (!strcmp(observation->item.scope,"podcast")) {
    if (!app->networked || app->sync.rec_absent || podcast_rejected(app)) return RF_MEDIA_OK;
    RFMediaResult result=rf_podcast_player_intent(&app->store,observation);
    if (result==RF_MEDIA_OK && observation->kind==RF_MEDIA_OBS_COMPLETE) rec_invalidate(app);
    return result;
  }
  if (!app->media_worker || app->media_closing ||
      rf_media_worker_status(app->media_worker).access!=RF_ACCESS_CONFIRMED) return RF_MEDIA_OK;
  RFMediaObservation captured=*observation;
  rf_media_worker_capture_view(app->media_store,&captured);
  RFMediaResult result=rf_media_worker_observe(app->media_worker,&captured);
  if (result<0 || observation->kind==RF_MEDIA_OBS_PLAYED) app->media_observation=result;
  app->dirty=1;
  return result;
}

// @relation(RF-SW-MEDIA-HELM-013, scope=line, role=Implementation)
static void media_local_failure(void *context,const RFMediaCopy *copy,RFMediaResult error)
{
  App *app=context;
  if (app->media_worker && !app->media_closing)
    (void)rf_media_worker_local_failure(app->media_worker,copy,error);
}

static void media_start(App *app)
{
  const RFNocProfile *profile=rf_noc_worker_profile(app->noc);
  if (!profile) return;
  char name[RF_MEDIA_ID_CAP]={0};
#ifdef __EMSCRIPTEN__
  if (!rf_web_media_namespace(name,sizeof name)) return;
  app->media_mounted=1;
#else
  /* The native NOC cache basename is the existing credential-scoped digest,
   * not a path or a credential. Use the same opaque namespace for both lanes. */
  const char *last=strrchr(profile->db,'/');
  last=last ? last+1 : profile->db;
  if (!*last || strlen(last)>=sizeof name) return;
  strcpy(name,last);
#ifdef __IPHONEOS__
  const RFIOSMediaFiles files={.acquire=rf_ios_native_lease_acquire,.release=rf_ios_native_lease_release};
  app->media_player_error=rf_ios_media_mount(app->window,app->renderer,name,&files);
#else
  app->media_player_error=rf_media_host_mount(name);
#endif
  app->media_mounted=app->media_player_error==RF_MEDIA_OK;
#endif
  (void)rf_media_store_open(&app->media_store,&app->store,NULL);
  (void)rf_media_worker_open(&app->media_worker,profile,name);
  if (app->media_mounted) {
    app->media_player_error=rf_media_session_open(&app->media_session,media_observe,app);
    rf_media_session_local_failure(app->media_session,media_local_failure);
    rf_media_session_podcast(app->media_session,&(RFMediaPodcastOps){
      .prepare=media_podcast_prepare,.next=media_podcast_next,.pin=media_podcast_pin});
  }
  app->media_foreground=1;
  app->media_last_pump=SDL_GetTicks();
}

static void media_surface(App *app,RFMediaSurface s)
{
  const RFMediaSurface *old=&app->media_surface;
  if (old->x==s.x && old->y==s.y && old->w==s.w && old->h==s.h && old->visible==s.visible) return;
  app->media_surface=s;
  if (app->media_session) rf_media_session_surface(app->media_session,&s);
}

static void media_foreground(App *app,int foreground)
{
  if (app->media_closing || app->media_foreground==foreground) return;
  app->media_foreground=foreground;
  if (!foreground) media_surface(app,(RFMediaSurface){0});
  if (app->media_session) rf_media_session_foreground(app->media_session,foreground);
  if (app->media_worker) {
    rf_media_worker_foreground(app->media_worker,foreground);
    if (foreground) app->media_status.device_ready=0;
  }
  media_invalidate(app);
}

static void media_place_surface(App *app)
{
  Pane *p=&app->panes[app->leaf];
  RFMediaSurface s={0};
  int video_height=media_video_height(app);
  if (video_height && app->media_foreground && !app->background &&
      !app_layer(app) && !pane_layer(p) && !app->slide && !app->strip_shift && !app->panel_gap) {
    int x=(app->multi ? pane_x(app,app->leaf) : 0)+12;
    int y=NAV_BAR_H+5;
    int w=app->width-24,h=video_height-10;
    int dw=0,dh=0;
    if (w>0 && x>=0 && x+w<=app->viewport_w &&
        SDL_GetRendererOutputSize(app->renderer,&dw,&dh)==0 && app->viewport_w>0 && app->viewport_h>0) {
      double scale=fmin((double)dw/app->viewport_w,(double)dh/app->viewport_h);
      s=(RFMediaSurface){(int)((dw-app->viewport_w*scale)/2+x*scale),
        (int)((dh-app->viewport_h*scale)/2+y*scale),(int)(w*scale),(int)(h*scale),1};
    }
  }
  media_surface(app,s);
}

static void media_update(App *app)
{
  Uint32 now=SDL_GetTicks();
  if (app->media_closing || !SDL_TICKS_PASSED(now,app->media_next_poll)) return;
  app->media_next_poll=now+80;
#if !defined(__EMSCRIPTEN__) && !defined(__IPHONEOS__)
  if (app->media_session) rf_media_host_pump(now-app->media_last_pump);
#endif
  app->media_last_pump=now;
  if (app->media_worker) {
    RFMediaWorkerStatus status=rf_media_worker_status(app->media_worker);
    RFMediaWorkerStatus old=app->media_status;
    app->media_status=status;
    if (status.access==RF_ACCESS_REJECTED && old.access!=RF_ACCESS_REJECTED) media_forget_art(app);
    if (status.connection==RF_MEDIA_CURRENT && old.connection!=RF_MEDIA_CURRENT) {
      for (size_t i=0;i<SDL_arraysize(app->media_art);i++) {
        if (!app->media_art[i].texture && !app->media_art[i].pending) app->media_art[i].key=(RFMediaKey){0};
      }
    }
    if (status.revision!=old.revision || status.access!=old.access || status.connection!=old.connection ||
        status.device_ready!=old.device_ready ||
        status.error!=old.error || status.usage.committed!=old.usage.committed || status.usage.partial!=old.usage.partial) {
      for (int i=LIST;i<=app->leaf;i++) if (app->panes[i].media) app->panes[i].media->armed=0;
      media_invalidate(app);
    }
    RFMediaOutcome outcome={0};
    for (unsigned i=0;i<16 && rf_media_worker_take(app->media_worker,&outcome)==RF_MEDIA_OK;i++) {
      if (!app->media_ticket || outcome.ticket!=app->media_ticket) continue;
      app->media_ticket=0;
      media_notice(app,outcome.result==RF_MEDIA_OK ? "Queued locally · Check Downloads or REC status for progress" : media_error(outcome.result));
      media_invalidate(app);
    }
    if (!app->background) media_art_take(app);
  }
  if (!app->media_session) return;
  rf_media_session_update(app->media_session);
  RFMediaSessionView current={0};
  RFMediaKey empty={0};
  rf_media_session_view(app->media_session,&current);
  const RFMediaKey *item=current.entry ? &current.entry->label.item : &empty;
  const RFMediaKey *occ=current.entry ? &current.entry->occurrence : &empty;
  /* A session can advance while the user is elsewhere. Give its system
   * metadata the same authorized cache as the visible SDL rows. */
  if (current.entry) media_art_request(app,&current.entry->label.artwork);
  int video=current.entry && !strncmp(current.entry->copy.mime,"video/",6) &&
    !current.audio_only && current.state!=RF_MEDIA_SESSION_FAILED;
  unsigned flags=(unsigned)(!!current.can_prev | (!!current.can_next<<1) | (!!current.can_seek<<2) |
    (!!current.audio_only<<3) | (!!current.fullscreen<<4) | (!!current.fill<<5) | ((current.checkpoint_error<0)<<6));
  if (app->media_state!=current.state || app->media_time!=current.position_ms || app->media_rate!=current.rate ||
      app->media_duration!=current.duration_ms || app->media_flags!=flags || app->media_video!=video ||
      app->media_session_error!=current.error ||
      app->media_index!=current.index ||
      app->media_count!=current.count || !rf_media_ui_key_equal(&app->media_playing,item) ||
      !rf_media_ui_key_equal(&app->media_occurrence,occ)) {
    app->media_state=current.state; app->media_time=current.position_ms; app->media_rate=current.rate;
    app->media_duration=current.duration_ms; app->media_flags=flags; app->media_video=video;
    app->media_session_error=current.error; app->media_index=current.index;
    app->media_count=current.count; app->media_playing=*item; app->media_occurrence=*occ;
    for (int i=LIST;i<=app->leaf;i++)
      if (app->panes[i].media_route==LINK_REC_NOW && app->panes[i].media) app->panes[i].media->valid=0;
    app->dirty=1;
  }
}

static void media_stop(App *app)
{
  if (app->media_closing) return;
  media_surface(app,(RFMediaSurface){0});
  if (app->media_session) rf_media_session_close(app->media_session); /* checkpoints while worker admits */
  app->media_session=NULL;
  app->media_closing=1;
  if (app->media_worker) rf_media_worker_stop(app->media_worker);
}

static int media_drain(App *app)
{
  if (app->media_worker) {
    if (rf_media_worker_close(app->media_worker)!=RF_MEDIA_OK) return 0;
    app->media_worker=NULL;
  }
  if (app->media_store) rf_media_store_close(app->media_store);
  app->media_store=NULL;
  if (app->media_mounted) {
#ifdef __IPHONEOS__
    (void)rf_ios_media_mount(NULL,NULL,NULL,NULL);
#elif !defined(__EMSCRIPTEN__)
    (void)rf_media_host_mount(NULL);
#endif
    app->media_mounted=0;
  }
  media_forget_art(app);
  return 1;
}
// @relation(RF-SW-MEDIA-HELM-019, RF-SW-MEDIA-HELM-024, RF-SW-MEDIA-HELM-027, RF-SW-REC-POD-004, scope=range_end)
#endif
