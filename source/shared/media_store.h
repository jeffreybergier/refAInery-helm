#ifndef RF_MEDIA_STORE_H
#define RF_MEDIA_STORE_H
#include "media_session.h"
#include "store.h"

typedef struct RFMediaStore RFMediaStore;
typedef enum {
  RF_MEDIA_PLAYLISTS, RF_MEDIA_OCCURRENCES, RF_MEDIA_ITEMS,
  RF_MEDIA_REC_JOBS, RF_MEDIA_DEVICE_JOBS, RF_MEDIA_REC_COPIES,
  RF_MEDIA_DEVICE_COPIES, RF_MEDIA_HISTORY
} RFMediaTable;
typedef enum {
  RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_QUEUED, RF_MEDIA_JOB_ACQUIRING,
  RF_MEDIA_JOB_PROCESSING, RF_MEDIA_JOB_TRANSFERRING, RF_MEDIA_JOB_PAUSED,
  RF_MEDIA_JOB_FAILED, RF_MEDIA_JOB_COMPLETE, RF_MEDIA_JOB_CANCELLED
} RFMediaJobState;
typedef enum { RF_MEDIA_UNKNOWN, RF_MEDIA_AVAILABLE, RF_MEDIA_UNAVAILABLE } RFMediaAvailability;
typedef enum { RF_MEDIA_REFRESH_UNKNOWN, RF_MEDIA_REFRESH_CURRENT,
  RF_MEDIA_REFRESH_RUNNING, RF_MEDIA_REFRESH_INCOMPLETE, RF_MEDIA_REFRESH_FAILED
} RFMediaRefresh;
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
  unsigned actions; /* worker-normalized action mask, see below */
} RFMediaRow;
typedef struct { RFMediaTable table; RFMediaKey parent; } RFMediaQuery;
typedef struct { uint64_t ordinal; int64_t time_ms; RFMediaKey key; } RFMediaCursor;
typedef enum {
  RF_MEDIA_REFRESH=0, RF_MEDIA_ACQUIRE, RF_MEDIA_ACQUIRE_PLAYLIST,
  RF_MEDIA_DEVICE_DOWNLOAD, RF_MEDIA_REC_PAUSE, RF_MEDIA_REC_RESUME,
  RF_MEDIA_REC_CANCEL, RF_MEDIA_REC_RETRY, RF_MEDIA_REC_REMOVE,
  RF_MEDIA_DEVICE_PAUSE, RF_MEDIA_DEVICE_RESUME, RF_MEDIA_DEVICE_CANCEL,
  RF_MEDIA_DEVICE_RETRY, RF_MEDIA_DEVICE_REMOVE, RF_MEDIA_HISTORY_REMOVE,
  RF_MEDIA_HISTORY_CLEAR, RF_MEDIA_SEND_OBSERVATION
} RFMediaAction;
#define RF_MEDIA_ACTION_BIT(action) (1u << (unsigned)(action))
typedef struct {
  RFMediaAction action;
  RFMediaKey key;
  RFMediaCopy copy;
  RFMediaObservation observation;
  char basis[RF_MEDIA_ID_CAP];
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
  uint64_t base_version, history_epoch;
  int frozen; /* replay the same normalized command and guards after uncertainty */
} RFMediaIntent;
typedef struct { RFMediaTable table; RFMediaKey key; int remove; const RFMediaRow *row; } RFMediaChange;
typedef RFMediaResult (*RFMediaIntentFn)(void *, const RFMediaIntent *);

/* Thread-confined; borrow both handles until close. NULL disk permits only
 * projection reads after schema setup. Do not nest writes in transactions on
 * the borrowed RFStore. */
RFMediaResult rf_media_store_open(RFMediaStore **, RFStore *, RFMediaDisk *);
void rf_media_store_close(RFMediaStore *);
RFMediaResult rf_media_store_get(RFMediaStore *, RFMediaTable, const RFMediaKey *, RFMediaRow *);
RFMediaResult rf_media_store_page(RFMediaStore *, const RFMediaQuery *,
    const RFMediaCursor *after, RFMediaRow *, size_t cap, size_t *count, RFMediaCursor *next);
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
