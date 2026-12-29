#ifndef RF_MEDIA_UI_MODEL_H
#define RF_MEDIA_UI_MODEL_H
#include "destination.h"
#include "media_store.h"
#include <string.h>

static inline int rf_media_ui_key_equal(const RFMediaKey *a,const RFMediaKey *b)
{ return !strcmp(a->scope,b->scope) && !strcmp(a->id,b->id); }

// @relation(RF-SW-MEDIA-HELM-021, scope=line, role=Implementation)
static inline size_t rf_media_ui_start_index(const RFMediaEntry *entries,size_t count,const RFMediaKey *occurrence)
{
  if (!occurrence) return 0;
  size_t i=0;
  while (i<count && !rf_media_ui_key_equal(&entries[i].occurrence,occurrence)) ++i;
  return i;
}

// @relation(RF-SW-MEDIA-HELM-016, scope=line, role=Implementation)
static inline int64_t rf_media_ui_seek(int64_t duration,int x,int width)
{
  if (duration<=0 || width<=0) return -1;
  if (x<=0) return 0;
  if (x>=width) return duration;
  return (duration/width)*x + (duration%width)*x/width;
}

typedef enum { VIDEO_MISSING, VIDEO_ACTIVE, VIDEO_FAILED, VIDEO_PLAYABLE } RFVideoState;

static inline int rf_video_rec_failure(const RFMediaVideo *v)
{ return !v->on_rec && v->rec.state==RF_MEDIA_JOB_FAILED; }

static inline RFVideoState rf_video_state(const RFMediaVideo *v)
{
  if (v->playable) return VIDEO_PLAYABLE;
  RFMediaJobState state=v->device.state;
  if (state==RF_MEDIA_JOB_FAILED) return VIDEO_FAILED;
  if (state==RF_MEDIA_JOB_QUEUED || state==RF_MEDIA_JOB_ACQUIRING || state==RF_MEDIA_JOB_PROCESSING ||
      state==RF_MEDIA_JOB_TRANSFERRING || state==RF_MEDIA_JOB_PAUSED) return VIDEO_ACTIVE;
  return !v->dismissed && rf_video_rec_failure(v) ? VIDEO_FAILED : VIDEO_MISSING;
}

/* A negative value means indeterminate, never a made-up percentage. */
static inline double rf_video_progress(const RFMediaVideo *v)
{
  int local=v->device.state==RF_MEDIA_JOB_TRANSFERRING || v->on_rec || v->device.total;
  const RFVideoJob *job=local ? &v->device : &v->rec;
  if (!job->total || job->state==RF_MEDIA_JOB_QUEUED || job->state==RF_MEDIA_JOB_FAILED) return -1.;
  double fraction=job->done>=job->total ? 1. : (double)job->done/job->total;
  return .5*(local+fraction);
}

static inline int rf_media_ui_playable(const RFMediaRow *row)
{
  return row->device_playable && row->entry.label.item.id[0] && row->entry.copy.representation.id[0] &&
    row->entry.copy.revision[0] && row->entry.copy.bytes &&
    rf_media_ui_key_equal(&row->entry.label.item,&row->entry.copy.item);
}

// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-030, scope=range_start, role=Implementation)
static inline int rf_media_ui_request(RFMediaRequest *out,RFMediaAccess access,RFMediaTable table,
    const RFMediaRow *row,RFMediaAction action)
{
  if ((unsigned)action>=RF_MEDIA_SEND_OBSERVATION || !rf_media_accepts(access,action)) return 0;
  if (action!=RF_MEDIA_REFRESH && action!=RF_MEDIA_HISTORY_CLEAR &&
      (!row || !(row->actions & RF_MEDIA_ACTION_BIT(action)) || !row->key.id[0])) return 0;
  *out=(RFMediaRequest){.action=action};
  if (action==RF_MEDIA_REFRESH) return table==RF_MEDIA_PLAYLISTS;
  if (action==RF_MEDIA_HISTORY_CLEAR || action==RF_MEDIA_HISTORY_REMOVE) {
    if (table!=RF_MEDIA_HISTORY || !row || !row->basis[0]) return 0;
    strcpy(out->basis,row->basis);
    if (action==RF_MEDIA_HISTORY_REMOVE) out->key=row->key;
    return 1;
  }
  if (action>=RF_MEDIA_REC_PAUSE && action<=RF_MEDIA_DEVICE_RETRY &&
      action!=RF_MEDIA_REC_REMOVE) {
    int device=action>=RF_MEDIA_DEVICE_PAUSE;
    if (table!=(device ? RF_MEDIA_DEVICE_JOBS : RF_MEDIA_REC_JOBS)) return 0;
    RFMediaJobState s=row->state;
    int active=s==RF_MEDIA_JOB_QUEUED || s==RF_MEDIA_JOB_ACQUIRING ||
      s==RF_MEDIA_JOB_PROCESSING || s==RF_MEDIA_JOB_TRANSFERRING;
    switch (action-(device ? RF_MEDIA_DEVICE_PAUSE : RF_MEDIA_REC_PAUSE)) {
      case 0: if (!active) return 0; break;
      case 1: if (s!=RF_MEDIA_JOB_PAUSED) return 0; break;
      case 2: if (!active && s!=RF_MEDIA_JOB_PAUSED && !(device && s==RF_MEDIA_JOB_FAILED)) return 0; break;
      case 3: if (s!=RF_MEDIA_JOB_FAILED && s!=RF_MEDIA_JOB_CANCELLED) return 0; break;
      default: return 0;
    }
  } else if (action==RF_MEDIA_ACQUIRE_PLAYLIST) {
    /* Stale confirmed membership remains eligible. The row action, not
     * display status, distinguishes it from unconfirmed membership. */
    if (table!=RF_MEDIA_PLAYLISTS || !row->entry_count) return 0;
  } else if (action==RF_MEDIA_ACQUIRE || action==RF_MEDIA_DEVICE_DOWNLOAD) {
    if (table!=RF_MEDIA_ITEMS ||
        (action==RF_MEDIA_ACQUIRE && row->rec_copy.revision[0]) ||
        (action==RF_MEDIA_DEVICE_DOWNLOAD && row->device_playable)) return 0;
  } else if (action==RF_MEDIA_REC_REMOVE || action==RF_MEDIA_DEVICE_REMOVE) {
    int device=action==RF_MEDIA_DEVICE_REMOVE;
    if (table!=RF_MEDIA_ITEMS && table!=(device ? RF_MEDIA_DEVICE_COPIES : RF_MEDIA_REC_COPIES)) return 0;
    if (device && !row->device_playable) return 0;
    const RFMediaCopy *copy=device ? &row->entry.copy : &row->rec_copy;
    if (!copy->bytes || !copy->representation.id[0] || !copy->revision[0] ||
        !rf_media_ui_key_equal(&copy->item,&row->key)) return 0;
    out->copy=*copy;
  } else return 0;
  out->key=row->key;
  return 1;
}
// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-030, scope=range_end)
#endif
