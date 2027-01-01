#ifndef RF_MEDIA_LABELS_H
#define RF_MEDIA_LABELS_H

/* Shared SDL text for normalized media projection and transport state. */
#include "media_store.h"
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

static const char *media_error(RFMediaResult result)
{
  switch (result) {
    case RF_MEDIA_EMPTY: return "Nothing available";
    case RF_MEDIA_PENDING: return "Waiting for acceptance…";
    case RF_MEDIA_DENIED: return "Not authorized";
    case RF_MEDIA_MISSING: return "No longer available";
    case RF_MEDIA_OFFLINE: return "Offline";
    case RF_MEDIA_BUSY: return "Busy · Try again";
    case RF_MEDIA_STALE: return "Selection changed · Check and retry";
    case RF_MEDIA_SPACE: return "Not enough device storage";
    case RF_MEDIA_UNSUPPORTED: return "Not supported";
    case RF_MEDIA_CORRUPT: return "Invalid media or response · Check status before retrying";
    default: return "Media operation failed · Check status before retrying";
  }
}

static const char *media_playback(RFMediaPlayback state)
{
  switch (state) {
    case RF_MEDIA_LOADING: return "Preparing";
    case RF_MEDIA_PLAYING: return "Playing";
    case RF_MEDIA_SESSION_PAUSED: return "Paused";
    case RF_MEDIA_SESSION_INTERRUPTED: return "Interrupted";
    case RF_MEDIA_SESSION_COMPLETE: return "Completed";
    case RF_MEDIA_SESSION_FAILED: return "Playback failed";
    default: return "Not playing";
  }
}

static const char *media_refresh(RFMediaRefresh state)
{
  switch (state) {
    case RF_MEDIA_REFRESH_CURRENT: return "Confirmed";
    case RF_MEDIA_REFRESH_RUNNING: return "Refreshing";
    case RF_MEDIA_REFRESH_INCOMPLETE: return "Incomplete playlist";
    case RF_MEDIA_REFRESH_BACKOFF: return "Provider backoff";
    case RF_MEDIA_REFRESH_BLOCKED: return "Provider blocked";
    case RF_MEDIA_REFRESH_FAILED: return "Refresh failed";
    default: return "Not yet confirmed";
  }
}

static const char *media_job(RFMediaJobState state)
{
  switch (state) {
    case RF_MEDIA_JOB_QUEUED: return "Queued";
    case RF_MEDIA_JOB_ACQUIRING: return "Acquiring";
    case RF_MEDIA_JOB_PROCESSING: return "Processing";
    case RF_MEDIA_JOB_TRANSFERRING: return "Transferring";
    case RF_MEDIA_JOB_PAUSED: return "Paused";
    case RF_MEDIA_JOB_FAILED: return "Failed";
    case RF_MEDIA_JOB_COMPLETE: return "Completed";
    case RF_MEDIA_JOB_CANCELLED: return "Cancelled";
    default: return "Waiting";
  }
}

static const char *media_playlist_kind(RFMediaPlaylistKind kind)
{
  switch (kind) {
    case RF_MEDIA_PLAYLIST_WATCH_LATER: return "Watch Later";
    case RF_MEDIA_PLAYLIST_LIKED: return "Liked Videos";
    case RF_MEDIA_PLAYLIST_ORDINARY: return "Playlist";
    default: return "Unclassified playlist";
  }
}

static const char *media_title(const RFMediaRow *row)
{
  if (!row->entry.label.title[0] && row->playlist_kind) return media_playlist_kind(row->playlist_kind);
  return row->entry.label.title[0] ? row->entry.label.title : row->entry.label.item.id[0] ?
    "Untitled media" : "Unavailable or untitled";
}

static void media_time(char *out,size_t cap,int64_t ms)
{
  if (ms<0) { snprintf(out,cap,"—"); return; }
  int64_t sec=ms/1000;
  if (sec>=3600) snprintf(out,cap,"%" PRId64 ":%02" PRId64 ":%02" PRId64,sec/3600,sec/60%60,sec%60);
  else snprintf(out,cap,"%" PRId64 ":%02" PRId64,sec/60,sec%60);
}

static void media_date(char *out,size_t cap,int64_t ms,int include_time)
{
  if (ms<0) return;
  int64_t seconds=ms/1000;
  time_t stamp=(time_t)seconds;
  struct tm utc;
  if ((int64_t)stamp!=seconds || !gmtime_r(&stamp,&utc)) return;
  (void)strftime(out,cap,include_time ? "%Y-%m-%d %H:%M UTC" : "%Y-%m-%d",&utc);
}

static const char *media_failure_text(RFMediaJobFailure failure,RFMediaResult error)
{
  static const char *const reasons[]={
    NULL,"Source unavailable","Acquisition blocked","Provider failed","Invalid media","No space on REC","Interrupted"
  };
  return reasons[failure] ? reasons[failure] : error<0 ? media_error(error) : NULL;
}

static const char *media_job_failure(const RFMediaRow *r)
{ return media_failure_text(r->job_failure,r->error); }

static void media_job_progress(char *out,size_t cap,const RFMediaRow *r)
{
  if (r->total_known || r->total_bytes)
    snprintf(out,cap,"%" PRIu64 "/%" PRIu64 " B",r->done_bytes,r->total_bytes);
  else snprintf(out,cap,"%" PRIu64 " B · Total unknown",r->done_bytes);
  size_t used=strlen(out);
  if (r->eta_seconds>=0) snprintf(out+used,cap-used," · ETA %" PRId64 " s",r->eta_seconds);
}

static const char *media_device_stage(const RFMediaRow *r)
{
  if (!r->entry.copy.revision[0] && r->state==RF_MEDIA_JOB_QUEUED) return "Waiting for REC";
  if (!r->entry.copy.revision[0] && r->state==RF_MEDIA_JOB_FAILED) return "Failed before transfer";
  return media_job(r->state);
}

#endif
