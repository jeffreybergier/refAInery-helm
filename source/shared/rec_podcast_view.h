#ifndef RF_REC_PODCAST_VIEW_H
#define RF_REC_PODCAST_VIEW_H
#include "podcast.h"
#include "podcast_cache.h"

// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static int podcast_can_play(const App *a,const RFPodEpisode *e)
{
  if (!a->media_session || podcast_rejected(a)) return 0;
  return e->file==POD_READY || (e->file!=POD_NO_AUDIO && podcast_online(a));
}

static int podcast_can_download(const App *a,const RFPodEpisode *e)
{
  return e->retained && podcast_online(a) &&
    (e->file==POD_NOT_SAVED || e->file==POD_FAILED || e->file==POD_STREAM);
}

static const char *podcast_file_label(const App *a,const RFPodEpisode *e)
{
  if (e->file==POD_NO_AUDIO) return "No audio";
  if (e->file==POD_READY) return "Downloaded";
  if (e->file==POD_CHECKING) return "Checking device copy…";
  if (e->file==POD_FAILED) return "Transfer failed";
  if (!podcast_online(a)) return "Unavailable while offline";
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

enum { POD_COVER_AHEAD=2, POD_FORWARD_ROWS=9, POD_REVERSE_ROWS=3 };
static int podcast_picture_part(App *a,const char *id,const RFPodEpisode *e,int request,int part)
{
  char event[72],key[MEDIA_KEY_SIZE];
  if (!rf_rec_id(e->artwork) || podcast_rejected(a)) return -1;
  snprintf(event,sizeof event,"podart:%s",e->artwork);
  if (rf_media_key_of(key,sizeof key,id,event,part)) return -1;
  int slot=media_cache_find(a,key);
  if (slot>=0 && !request) a->media_tick[slot]=++a->media_clock;
  if (slot<0 && request && !media_failed(a,key)) {
#ifdef RF_BENCH_ARTWORK
    (void)bench_art_request(id,event,request==POD_COVER_AHEAD);
#else
    if (request==POD_COVER_AHEAD) (void)rf_noc_worker_podcast_ahead(a->noc,id,event);
    else rf_noc_worker_media_request(a->noc,id,event,part);
#endif
  }
  return slot;
}

static int podcast_picture(App *a,const char *id,const RFPodEpisode *e,int request)
{
  return podcast_picture_part(a,id,e,request,RF_POD_PREVIEW);
}

/* Fill only spare preview slots, from the mounted page. Lookahead cannot
 * start network traffic. Reset pending guesses on reversal or page swap. */
static void podcast_window(App *a,RFRecView *v,RFRange visible)
{
  int first=SDL_max((int)visible.first,v->first),end=SDL_min((int)visible.end,v->first+v->n);
  if (end<=first) return;
  for (int i=first;i<end;++i) {
    const RFRecRow *r=&v->rows[i-v->first];
    (void)podcast_picture(a,r->id,&r->episode,1);
  }
  if (first==v->cover_first && end==v->cover_end && v->cover_page==v->first) return;
  if (first!=v->cover_first) v->cover_reverse=first<v->cover_first;
  v->cover_first=first; v->cover_end=end; v->cover_page=v->first;
#ifdef RF_BENCH_ARTWORK
  bench_art_reset_ahead();
#else
  rf_noc_worker_podcast_reset(a->noc);
#endif
  int spare=SDL_min(POD_FORWARD_ROWS+POD_REVERSE_ROWS,MEDIA_PREVIEWS-(end-first));
  for (int i=0;i<spare;++i) {
    int reverse=v->cover_reverse^(i>=POD_FORWARD_ROWS);
    int distance=i<POD_FORWARD_ROWS ? i : i-POD_FORWARD_ROWS;
    int row=reverse ? first-1-distance : end+distance;
    if (row<v->first || row>=v->first+v->n) continue;
    const RFRecRow *r=&v->rows[row-v->first];
    (void)podcast_picture(a,r->id,&r->episode,POD_COVER_AHEAD);
  }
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

static void podcast_notes_controls(App *a,RFControls *pass,SDL_Rect bar)
{
  RFRecView *v=&a->pane->rec;
  const char *play=a->podcast_loading ? "Preparing…" :
    rf_media_bookmark_eligible(v->episode.position,v->episode.duration) ? "Resume" : "Play";
  podcast_button(pass,bar,2,0,ELEM_POD_PLAY,play,a->podcast_loading || !podcast_can_play(a,&v->episode));
  podcast_button(pass,bar,2,1,ELEM_POD_DOWNLOAD,"Download",!podcast_can_download(a,&v->episode));
}

static void podcast_notes_action(App *a,Pane *p,int id)
{
  RFRecView *v=&p->rec;
  if (id==ELEM_POD_PLAY) {
    if (a->podcast_loading || !podcast_can_play(a,&v->episode)) return;
    /* Offline, verify the local copy before selecting shared playback. */
    if (!podcast_online(a)) {
      RFMediaCopy local;
      if (rf_podcast_copy(&a->store,p->thread,&local)!=1) {
        p->notice="No playable device copy";
        rec_invalidate(a);
        return;
      }
    }
    podcast_play(a,p->thread,v->playlist);
    return;
  }
  if (id==ELEM_POD_DOWNLOAD) {
    if (!podcast_can_download(a,&v->episode)) return;
    p->notice=rf_podcast_request(&a->store,p->thread,0) ? "Download requested" : "Could not request download";
  }
  rec_invalidate(a);
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)

#endif
