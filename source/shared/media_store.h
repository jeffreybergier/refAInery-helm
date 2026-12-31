#ifndef RF_MEDIA_STORE_H
#define RF_MEDIA_STORE_H
#include "media_session.h"
#include "store.h"

typedef struct RFMediaStore RFMediaStore;
typedef enum {
  RF_MEDIA_PLAYLISTS, RF_MEDIA_OCCURRENCES, RF_MEDIA_ITEMS,
  RF_MEDIA_REC_JOBS, RF_MEDIA_DEVICE_JOBS, RF_MEDIA_REC_COPIES,
  RF_MEDIA_DEVICE_COPIES, RF_MEDIA_HISTORY, RF_MEDIA_SYNC
} RFMediaTable;
typedef enum {
  RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_QUEUED, RF_MEDIA_JOB_ACQUIRING,
  RF_MEDIA_JOB_PROCESSING, RF_MEDIA_JOB_TRANSFERRING, RF_MEDIA_JOB_PAUSED,
  RF_MEDIA_JOB_FAILED, RF_MEDIA_JOB_COMPLETE, RF_MEDIA_JOB_CANCELLED
} RFMediaJobState;
typedef enum { RF_MEDIA_UNKNOWN, RF_MEDIA_AVAILABLE, RF_MEDIA_UNAVAILABLE } RFMediaAvailability;

/* Flat playlists can omit availability. REC accepts an explicit acquisition
 * attempt for these videos without claiming they are already playable. */
static inline int rf_media_can_attempt_acquisition(RFMediaAvailability source)
{
  return source==RF_MEDIA_AVAILABLE || source==RF_MEDIA_UNKNOWN;
}
typedef enum { RF_MEDIA_REFRESH_UNKNOWN, RF_MEDIA_REFRESH_CURRENT,
  RF_MEDIA_REFRESH_RUNNING, RF_MEDIA_REFRESH_INCOMPLETE, RF_MEDIA_REFRESH_FAILED,
  RF_MEDIA_REFRESH_BACKOFF, RF_MEDIA_REFRESH_BLOCKED
} RFMediaRefresh;
typedef enum { RF_MEDIA_PLAYLIST_UNKNOWN, RF_MEDIA_PLAYLIST_WATCH_LATER,
  RF_MEDIA_PLAYLIST_LIKED, RF_MEDIA_PLAYLIST_ORDINARY } RFMediaPlaylistKind;
typedef enum { RF_MEDIA_SYNC_NO_FAILURE, RF_MEDIA_SYNC_MISSING_CREDENTIALS,
  RF_MEDIA_SYNC_INVALID_CREDENTIALS, RF_MEDIA_SYNC_EXPIRED_CREDENTIALS, RF_MEDIA_SYNC_REJECTED_CREDENTIALS,
  RF_MEDIA_SYNC_EXTRACTOR_MISSING, RF_MEDIA_SYNC_EXTRACTION_FAILED, RF_MEDIA_SYNC_THROTTLED,
  RF_MEDIA_SYNC_NETWORK, RF_MEDIA_SYNC_PAGINATION } RFMediaSyncFailure;
typedef enum { RF_MEDIA_JOB_NO_FAILURE, RF_MEDIA_JOB_UNAVAILABLE, RF_MEDIA_JOB_BLOCKED,
  RF_MEDIA_JOB_PROVIDER_FAILED, RF_MEDIA_JOB_INVALID_MEDIA, RF_MEDIA_JOB_NO_SPACE,
  RF_MEDIA_JOB_INTERRUPTED } RFMediaJobFailure;
#define RF_MEDIA_SYNC_KEY ((RFMediaKey){"rec","sync"})
typedef struct {
  RFMediaKey key, playlist, occurrence, job;
  char basis[RF_MEDIA_ID_CAP]; /* history mutation context where applicable */
  RFMediaEntry entry;
  RFMediaCopy rec_copy;
  RFMediaAvailability source;
  RFMediaRefresh refresh;
  RFMediaJobState state;
  RFMediaResult error;
  uint64_t ordinal, done_bytes, total_bytes, entry_count, rec_count, device_count;
  int64_t activity_ms, published_ms, refreshed_ms;
  int viewed, completed, device_playable;
  unsigned actions; /* eligible operations for this resource, independent of credentials */
  RFMediaPlaylistKind playlist_kind;
  RFMediaSyncFailure sync_failure;
  RFMediaJobFailure job_failure;
  RFMediaJobState acquisition; /* device jobs: state is the independent transfer stage */
  int64_t next_eligible_ms, eta_seconds; /* -1 means unknown */
  int total_known;
} RFMediaRow;
/* Playlist window: one occurrence plus only the job fields needed by a row. */
typedef struct {
  RFMediaKey key;
  RFMediaJobState state;
  RFMediaJobFailure failure;
  RFMediaResult error;
  unsigned actions;
  uint64_t done, total;
  int64_t updated;
} RFVideoJob;
typedef struct {
  RFMediaKey occurrence;
  RFMediaLabel label;
  RFVideoJob rec, device;
  uint64_t ordinal;
  int64_t duration_ms;
  unsigned actions;
  int playable, on_rec, dismissed;
} RFMediaVideo;
typedef struct { RFMediaTable table; RFMediaKey parent; } RFMediaQuery;
typedef struct { uint64_t ordinal; int64_t time_ms; RFMediaKey key; } RFMediaCursor;
typedef enum {
  /* Persisted numbers and action bits: zero is decode-only for old journals. */
  RF_MEDIA_RETIRED_REFRESH=0, RF_MEDIA_ACQUIRE, RF_MEDIA_ACQUIRE_PLAYLIST,
  RF_MEDIA_DEVICE_DOWNLOAD, RF_MEDIA_REC_PAUSE, RF_MEDIA_REC_RESUME,
  RF_MEDIA_REC_CANCEL, RF_MEDIA_REC_RETRY, RF_MEDIA_REC_REMOVE,
  RF_MEDIA_DEVICE_PAUSE, RF_MEDIA_DEVICE_RESUME, RF_MEDIA_DEVICE_CANCEL,
  RF_MEDIA_DEVICE_RETRY, RF_MEDIA_DEVICE_REMOVE, RF_MEDIA_HISTORY_REMOVE,
  RF_MEDIA_HISTORY_CLEAR, RF_MEDIA_SEND_OBSERVATION
} RFMediaAction;
#define RF_MEDIA_ACTION_BIT(action) (1u << (unsigned)(action))

/* Only a successful authenticated request establishes access. Transport
 * failures leave the last result for this cache scope unchanged. */
typedef enum { RF_ACCESS_UNCHECKED, RF_ACCESS_CONFIRMED, RF_ACCESS_REJECTED } RFMediaAccess;
static inline int rf_media_local_action(RFMediaAction action)
{
  return action>=RF_MEDIA_DEVICE_PAUSE && action<=RF_MEDIA_DEVICE_REMOVE;
}
static inline int rf_media_accepts(RFMediaAccess access,RFMediaAction action)
{
  return action>=RF_MEDIA_ACQUIRE && action<=RF_MEDIA_SEND_OBSERVATION &&
    (access==RF_ACCESS_CONFIRMED || rf_media_local_action(action));
}
typedef struct {
  RFMediaAction action;
  RFMediaKey key;
  RFMediaCopy copy;
  RFMediaObservation observation;
  char basis[RF_MEDIA_ID_CAP];
  /* One-shot DEVICE_DOWNLOAD admission guards, not replay fields. On admission
   * the durable intent holds the selected REC job and a fresh operation ID. */
  char retry_rec[RF_MEDIA_ID_CAP], replace_device[37];
} RFMediaRequest;
typedef struct {
  char id[RF_MEDIA_ID_CAP], order[RF_MEDIA_ID_CAP];
  RFMediaRequest request;
  RFMediaJobState acquisition, transfer;
  RFMediaKey rec_job;
  RFMediaCopy source;
  uint64_t offset;
  RFMediaResult error;
  char receipt[RF_MEDIA_ID_CAP];
  char wire_play_id[37]; /* UUIDv4 assigned by worker; equals id for a start */
  char predecessor[37]; /* exact earlier local observation, if required by a new start */
  uint64_t base_version, history_epoch;
  int frozen; /* replay the same normalized command and guards after uncertainty */
} RFMediaIntent;
typedef struct { RFMediaTable table; RFMediaKey key; int remove; const RFMediaRow *row; } RFMediaChange;
typedef RFMediaResult (*RFMediaIntentFn)(void *, const RFMediaIntent *);

/* Thread-confined; borrow both handles until close. A NULL disk opens an
 * existing projection without DDL or lock waits (MISSING until initialized).
 * Only the writer creates the required schema. Do not nest writes in
 * transactions on the borrowed RFStore. */
RFMediaResult rf_media_store_open(RFMediaStore **, RFStore *, RFMediaDisk *);
/* Optional worker maintenance, outside caller transactions. OK can mean
 * a large legacy projection was left alone. Reads work with none or only
 * some of these indexes. BUSY also covers a cancelled build. */
RFMediaResult rf_media_store_upgrade_indexes(RFMediaStore *);
void rf_media_store_close(RFMediaStore *);
RFMediaResult rf_media_store_get(RFMediaStore *, RFMediaTable, const RFMediaKey *, RFMediaRow *);
RFMediaResult rf_media_store_page(RFMediaStore *, const RFMediaQuery *,
    const RFMediaCursor *after, RFMediaRow *, size_t cap, size_t *count, RFMediaCursor *next);
/* Recent work for a canonical item, independent of playlist membership.
 * active_only selects compatible REC work (including paused acquisition). */
RFMediaResult rf_media_store_item_job(RFMediaStore *,RFMediaTable,const RFMediaKey *,int active_only,RFMediaRow *);
int rf_media_store_playable_count(RFMediaStore *);
RFMediaResult rf_media_store_video_count(RFMediaStore *,const RFMediaKey *,int *total);
/* Skip relative to the inclusive anchor, or the beginning for random access. */
RFMediaResult rf_media_store_video_window(RFMediaStore *,const RFMediaKey *,const RFMediaCursor *anchor,
    int skip,RFMediaVideo *,int capacity,int *loaded);
/* Copy-out of the current playable index; no disk access or playback. */
RFMediaResult rf_media_store_queue(RFMediaStore *, const RFMediaKey *playlist,
    RFMediaEntry **, size_t *count);
void rf_media_store_queue_free(RFMediaEntry *);
RFMediaResult rf_media_store_apply(RFMediaStore *, const RFMediaChange *, size_t count,
    const char *checkpoint);
/* Stage remote upserts only (unique per walk). Publish after the worker
 * validates the terminal page; abort every interrupted walk. Local rows
 * and adapter-backed intents are outside snapshot replacement. */
RFMediaResult rf_media_store_snapshot_begin(RFMediaStore *);
RFMediaResult rf_media_store_snapshot_stage(RFMediaStore *, const RFMediaChange *, size_t count);
RFMediaResult rf_media_store_snapshot_publish(RFMediaStore *);
void rf_media_store_snapshot_abort(RFMediaStore *);
/* Worker owns authorization, transitions, and disk reconciliation. Store
 * the intent before side effects; a playable DEVICE_COPIES row must carry
 * the worker-verified exact descriptor in entry.copy. */
RFMediaResult rf_media_store_intent_put(RFMediaStore *, const RFMediaIntent *);
RFMediaResult rf_media_store_intent_remove(RFMediaStore *, const char *id);
/* Ordered by unique worker-assigned order. The callback borrows the intent
 * for the call and must not reenter the store or disk. */
RFMediaResult rf_media_store_intents(RFMediaStore *, RFMediaIntentFn, void *);

#endif
