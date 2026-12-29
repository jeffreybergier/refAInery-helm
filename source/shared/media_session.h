#ifndef RF_MEDIA_SESSION_H
#define RF_MEDIA_SESSION_H

#include "media_adapter.h"

/* Shared by transport and the corresponding previous/skip controls. */
#define RF_MEDIA_SHORT_MS INT64_C(480000)
#define RF_MEDIA_RESTART_MS INT64_C(5000)

static inline int rf_media_long(int64_t duration) { return duration > RF_MEDIA_SHORT_MS; }
static inline int rf_media_bookmark_eligible(int64_t position, int64_t duration)
{
  /* Strictly inside (10%, 90%), with no floating-point rounding or overflow. */
  return rf_media_long(duration) && position > duration / 10 && position < duration - duration / 10;
}

/* Owned by the UI thread. View entries are borrowed until the next call or
 * player event. Observe must copy/enqueue synchronously and never reenter.
 * View.error also surfaces observation admission failures without stopping play. */
typedef struct RFMediaSession RFMediaSession;
typedef struct {
  RFMediaKey occurrence; /* nonempty for playlist; empty for standalone */
  RFMediaLabel label;
  RFMediaCopy copy;
  int64_t duration_ms, bookmark_ms;
  char viewing_basis[RF_MEDIA_ID_CAP]; /* opaque REC reconciliation context */
} RFMediaEntry;
typedef enum {
  RF_MEDIA_IDLE, RF_MEDIA_LOADING, RF_MEDIA_PLAYING, RF_MEDIA_SESSION_PAUSED,
  RF_MEDIA_SESSION_INTERRUPTED, RF_MEDIA_SESSION_COMPLETE, RF_MEDIA_SESSION_FAILED
} RFMediaPlayback;
typedef struct {
  RFMediaPlayback state;
  size_t index, count;
  int64_t position_ms, duration_ms;
  int64_t recent_until; /* Unix seconds, set only after actual playback */
  double rate;
  int audio_only, fullscreen, fill, can_prev, can_next, can_seek, podcast;
  RFMediaResult checkpoint_error; /* a podcast intention not yet admitted */
  RFMediaResult error;
  const RFMediaEntry *entry;
} RFMediaSessionView;
typedef enum {
  RF_MEDIA_OBS_PLAYED, RF_MEDIA_OBS_TICK, RF_MEDIA_OBS_PAUSE,
  RF_MEDIA_OBS_SEEK, RF_MEDIA_OBS_INTERRUPT, RF_MEDIA_OBS_STOP,
  RF_MEDIA_OBS_LEAVE, RF_MEDIA_OBS_COMPLETE
} RFMediaObservationKind;
typedef enum { RF_MEDIA_BOOKMARK_KEEP, RF_MEDIA_BOOKMARK_SET,
               RF_MEDIA_BOOKMARK_CLEAR } RFMediaBookmark;
typedef struct {
  RFMediaObservationKind kind;
  RFMediaKey item;
  uint64_t play_id, sequence;
  int64_t position_ms, duration_ms, observed_unix_ms;
  RFMediaBookmark bookmark;
  char basis[RF_MEDIA_ID_CAP];
} RFMediaObservation;
typedef RFMediaResult (*RFMediaObserveFn)(void *, const RFMediaObservation *);
RFMediaResult rf_media_session_open(RFMediaSession **, RFMediaObserveFn, void *);
typedef void (*RFMediaLocalFailureFn)(void *, const RFMediaCopy *, RFMediaResult);
/* Main-thread notification using the session's context; the copy is borrowed. */
void rf_media_session_local_failure(RFMediaSession *, RFMediaLocalFailureFn);
/* Main-thread wake after processing an accepted platform event. Schedule UI
 * work; do not reenter the session from the callback. */
void rf_media_session_wake(RFMediaSession *, void (*wake)(void *));

/* Freeze IDs and positions, not a full copy descriptor per library episode.
 * lookup resolves one specific ID, never the current order of a playlist.
 * prepare may request bytes only on selection or explicit retry. */
typedef struct { char id[65]; int64_t bookmark_ms; } RFPodcastSlot;
typedef struct {
  RFMediaResult (*prepare)(void *, const RFMediaEntry *, RFMediaCopy *, int request);
  RFMediaResult (*lookup)(void *, const char *id, RFMediaEntry *);
  void (*pin)(void *, const char *id);
} RFMediaPodcastOps;
void rf_media_session_podcast(RFMediaSession *, const RFMediaPodcastOps *);
RFMediaResult rf_media_session_podcast_start(RFMediaSession *, const RFMediaEntry *);
RFMediaResult rf_media_session_podcast_list(RFMediaSession *, const RFPodcastSlot *, size_t count, size_t start);
void rf_media_session_update(RFMediaSession *);
RFMediaResult rf_media_session_start(RFMediaSession *, const RFMediaEntry *,
    size_t count, size_t start, int resume);
RFMediaResult rf_media_session_command(RFMediaSession *, const RFMediaCommand *);
void rf_media_session_view(const RFMediaSession *, RFMediaSessionView *);
void rf_media_session_surface(RFMediaSession *, const RFMediaSurface *);
void rf_media_session_foreground(RFMediaSession *, int foreground);
void rf_media_session_close(RFMediaSession *);

#endif
