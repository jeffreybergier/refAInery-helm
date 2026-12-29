#ifndef RF_REC_PODCAST_VIEW_H
#define RF_REC_PODCAST_VIEW_H
#include "podcast.h"
#include "podcast_cache.h"

// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static int podcast_online(const App *a)
{
  return a->networked && !a->sync.rec_absent && a->sync.rec.state!=RF_UNAUTHORIZED &&
    (a->sync.rec.state==RF_CURRENT || a->media_status.connection==RF_MEDIA_CURRENT);
}

static int podcast_can_play(const App *a,const RFPodEpisode *e)
{
  if (!a->media_session || a->sync.rec.state==RF_UNAUTHORIZED || a->media_status.read_denied) return 0;
  return e->file==POD_READY || (e->file!=POD_NO_AUDIO && podcast_online(a) &&
    (e->retained || podcast_write_allowed(a,a->media_status.actions)));
}

static int podcast_can_download(const App *a,const RFPodEpisode *e)
{
  return podcast_write_allowed(a,a->media_status.actions) && podcast_online(a) &&
    (e->file==POD_NOT_SAVED || e->file==POD_FAILED || e->file==POD_STREAM);
}

static const char *podcast_file_label(const App *a,const RFPodEpisode *e)
{
  if (e->file==POD_NO_AUDIO) return "No audio";
  if (e->file==POD_READY) return "Downloaded";
  if (e->file==POD_CHECKING) return "Checking device copy…";
  if (e->file==POD_FAILED) return "Transfer failed";
  if (!podcast_online(a)) return "Not saved offline";
  if (e->file==POD_PENDING) return "Download pending";
  if (e->file==POD_STREAM) return "Stream via REC";
  return "Not downloaded";
}

static void podcast_clock(char out[32],int64_t ms)
{
  int64_t s=ms/1000;
  if (s>=3600) snprintf(out,32,"%" PRId64 ":%02" PRId64 ":%02" PRId64,s/3600,s/60%60,s%60);
  else snprintf(out,32,"%" PRId64 ":%02" PRId64,s/60,s%60);
}

static int podcast_picture(App *a,const char *id,const RFPodEpisode *e,int request)
{
  char event[72],key[MEDIA_KEY_SIZE];
  if (!rf_rec_id(e->artwork) || a->sync.rec.state==RF_UNAUTHORIZED || a->media_status.read_denied) return -1;
  snprintf(event,sizeof event,"podart:%s",e->artwork);
  if (rf_media_key_of(key,sizeof key,id,event,-1)) return -1;
  int slot=media_cache_find(a,key);
  if (slot<0 && request && !media_failed(a,key)) rf_noc_worker_media_request(a->noc,id,event,-1);
  return slot;
}

static void podcast_retry_artwork(App *a)
{
  for (size_t i=0;i<SDL_arraysize(a->failed_media);++i) {
    char *event=strchr(a->failed_media[i],'\x1f');
    if (event && !strncmp(event+1,"podart:",7)) a->failed_media[i][0]=0;
  }
}

static void podcast_notes_status(App *a,const Pane *p,int row,int x,int y,int width)
{
  const RFRecView *v=&p->rec;
  const RFPodEpisode *e=&v->episode;
  if (row==3) {
    char duration[32],position[32],line[128];
    podcast_clock(duration,e->duration); podcast_clock(position,e->position);
    snprintf(line,sizeof line,"%s%s%s%s%s",v->seen ? "Played" : "Unplayed",e->duration>0 ? " · " : "",
      e->duration>0 ? duration : "",e->position>0 ? " · Resume at " : "",e->position>0 ? position : "");
    rf_label(&a->ui,line,x+18,y,width-36,1,RF_NOTE_MUTED);
  } else if (row==4) {
    char line[192];
    snprintf(line,sizeof line,"%s%s%s",podcast_file_label(a,e),
      e->file==POD_FAILED && *v->file_error ? " · " : "",e->file==POD_FAILED ? v->file_error : "");
    rf_label(&a->ui,line,x+18,y,width-36,1,e->file==POD_FAILED ? RF_ACCENT : RF_NOTE_MUTED);
  }
}

static void podcast_button(RFControls *pass,SDL_Rect bar,int columns,int slot,int id,const char *text,int disabled)
{
  int left=(bar.w+8)*slot/columns,right=(bar.w+8)*(slot+1)/columns;
  rf_control(pass,(RFControl){.id=id,.title=text,.disabled=disabled,
    .frame={bar.x+left,bar.y,right-left-8,bar.h}});
}

static int podcast_can_queue(const App *a,const RFRecView *v)
{
  return v->valid && podcast_write_allowed(a,a->media_status.actions) &&
    v->queue_version>=0 && (v->episode.ordinal>0 || v->episode.file!=POD_NO_AUDIO);
}

static void podcast_notes_controls(App *a,RFControls *pass,SDL_Rect bar)
{
  RFRecView *v=&a->pane->rec;
  int queue=podcast_can_queue(a,v);
  if (v->episode.ordinal>0) {
    podcast_button(pass,bar,2,0,ELEM_POD_UP,"Move up",!queue || !*v->previous);
    podcast_button(pass,bar,2,1,ELEM_POD_DOWN,"Move down",!queue || !*v->next);
    bar.y-=36;
  }
  const char *play=v->episode.position>0 ? "Resume" : "Play";
  podcast_button(pass,bar,3,0,ELEM_POD_PLAY,play,!podcast_can_play(a,&v->episode));
  podcast_button(pass,bar,3,1,ELEM_POD_DOWNLOAD,"Download",!podcast_can_download(a,&v->episode));
  podcast_button(pass,bar,3,2,ELEM_POD_QUEUE,v->episode.ordinal>0 ? "Remove" : "Add to Up Next",!queue);
}

static void podcast_notes_action(App *a,Pane *p,int id)
{
  RFRecView *v=&p->rec;
  if (id==ELEM_POD_PLAY) {
    if (!podcast_can_play(a,&v->episode)) return;
    /* Offline, verify the local copy. Online, the worker can fetch retained
     * audio for read-only profiles without asking REC to acquire it. */
    if (!podcast_online(a)) {
      RFMediaCopy local;
      if (rf_podcast_copy(&a->store,p->thread,&local)!=1) {
        p->notice="No playable device copy";
        rec_invalidate(a);
        return;
      }
    }
    podcast_play(a,p->thread);
    return;
  }
  if (id==ELEM_POD_DOWNLOAD) {
    if (!podcast_can_download(a,&v->episode)) return;
    p->notice=rf_podcast_request(&a->store,p->thread,0) ? "Download requested" : "Could not request download";
  } else {
    if (!podcast_can_queue(a,v) || !podcast_write_allowed(a,media_grants(a))) return;
    const char *before="",*action=NULL;
    if (id==ELEM_POD_QUEUE) action=v->episode.ordinal ? "remove" : "enqueue";
    if (id==ELEM_POD_UP && *v->previous) { action="move"; before=v->previous; }
    if (id==ELEM_POD_DOWN && *v->next) { action="move"; before=v->after_next; }
    if (!action) return;
    p->notice=rf_podcast_queue(&a->store,p->thread,action,0,v->queue_version,before) ?
      "Up Next change pending" : "Queue changed or unavailable · Check it and retry";
  }
  rec_invalidate(a);
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
enum { POD_SETTINGS_OTHER, POD_SETTINGS_NETWORK, POD_SETTINGS_USAGE, POD_SETTINGS_FAILURES,
#ifdef __EMSCRIPTEN__
       POD_SETTINGS_PERSIST,
#endif
       POD_SETTINGS_ROWS };

static void podcast_settings_draw(App *a,const RFPodSettings *p,int row,int x,int y,int width,RFState state)
{
  char detail[128];
  RFCell c={.style=RF_CELL_SUBTITLE,.disabled=1};
  switch (row) {
    case POD_SETTINGS_OTHER:
      c.title="Allow other networks";
      c.subtitle=p->ready ? (p->allow_other ? "Automatic downloads may use any network" : "Automatic downloads use Wi-Fi only") :
        "Device storage is starting or unavailable";
      c.accessory=p->allow_other ? CELL_CHECK : CELL_PLAIN; c.disabled=!p->ready;
      break;
    case POD_SETTINGS_NETWORK:
      c.title=p->wifi==1 ? "Wi-Fi verified" : p->wifi==0 ? "Not on Wi-Fi" : "Network type unknown";
      c.subtitle=p->allow_other || p->wifi==1 ? "Automatic downloads allowed by network setting" :
        "Automatic downloads paused · Use Download or opt in";
      break;
    case POD_SETTINGS_USAGE:
      c.title="Device audio storage";
      if (p->available<0) snprintf(detail,sizeof detail,"%.1f MiB used · Free space unknown",p->usage/1048576.0);
      else snprintf(detail,sizeof detail,"%.1f MiB used · %.1f MiB free",p->usage/1048576.0,p->available/1048576.0);
      c.subtitle=p->ready ? detail : "Storage usage unavailable";
      break;
    case POD_SETTINGS_FAILURES:
      snprintf(detail,sizeof detail,"%d failed transfer%s",p->failed,p->failed==1 ? "" : "s");
      c.title=detail; c.subtitle=*p->error ? p->error : "Open an episode to check or retry its download";
      c.subtitle_tone=p->failed || *p->error ? CELL_ALERT : CELL_DEFAULT;
      break;
#ifdef __EMSCRIPTEN__
    case POD_SETTINGS_PERSIST:
      c.title=p->persisted==1 ? "Browser persistence granted" : "Request browser persistence";
      c.subtitle=p->persisted==1 ? "The browser reports persistent storage" : "Not granted · The browser may evict device copies";
      c.disabled=!p->ready || p->persisted==1;
      break;
#endif
    default: return;
  }
  rf_cell_draw(&a->ui,(SDL_Rect){x,y,width,RF_CELL_HEIGHT},c,state);
}

static void podcast_settings_action(App *a,Pane *p,int row)
{
  if (!p->rec.settings.ready || !a->networked) return;
  int ok;
  if (row==POD_SETTINGS_OTHER) ok=rf_podcast_setting(&a->store,"allow_other",!p->rec.settings.allow_other);
#ifdef __EMSCRIPTEN__
  else if (row==POD_SETTINGS_PERSIST && p->rec.settings.persisted!=1) ok=rf_podcast_setting(&a->store,"persist",1);
#endif
  else return;
  p->notice=ok ? NULL : "Could not update podcast settings";
  rec_invalidate(a);
}

/* Worker and UI use separate SQLite handles. Notice background cache commits
 * only while a podcast pane is visible, and never requery on every frame. */
static void podcast_poll_ui(App *a)
{
  if (a->background || !a->networked) return;
  int visible=0;
  for (int i=LIST;i<=a->leaf;++i) {
    const Pane *p=&a->panes[i];
    if (!p->rec.podcast || p->module!=RF_REC) continue;
    if (!a->multi && i!=a->leaf) continue;
    if (a->multi && (pane_x(a,i)+a->width<=0 || pane_x(a,i)>=a->viewport_w)) continue;
    if (p->down || p->lv.fling || p->lv.bar) return;
    visible=1;
  }
  Uint32 now=SDL_GetTicks();
  if (!visible || !SDL_TICKS_PASSED(now,a->podcast_poll)) return;
  a->podcast_poll=now+500;
  int version=rec_scalar(&a->store,"PRAGMA data_version","");
  if (version!=a->podcast_data_version) {
    a->podcast_data_version=version;
    rec_invalidate(a);
  }
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)
#endif
