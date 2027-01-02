#ifndef RF_NOC_WORKER_H
#define RF_NOC_WORKER_H
#include "store.h"
#include "noc_sync.h"
#include "noc_assets.h"
#include "noc_platform.h"

typedef struct RFNocWorker RFNocWorker;
/* Missing profile means synthetic mode (0); malformed profile is an error (-1). */
int rf_noc_worker_config(RFNocWorker **out, const char *prefs, char *db, size_t size);
/* Immutable; the sibling media lane must drain before this worker closes. */
const RFNocProfile *rf_noc_worker_profile(const RFNocWorker *);
int rf_noc_worker_start(RFNocWorker *worker);
/* One action in flight; bodyless FLOOR "read" receipts can wait in a bounded
 * FIFO. Other actions still reject while busy. "statistics" takes a session key. */
int rf_noc_worker_action(RFNocWorker *worker, const char *kind, const char *path,
                         const char *json);
unsigned rf_noc_mail_revision(RFNocWorker *w);
void rf_noc_mail_refresh(RFNocWorker *w);
int rf_noc_worker_mail(RFNocWorker *worker, const RFMailQuery *query);
int rf_noc_worker_mail_action(RFNocWorker *worker, RFMailJob *job);
int rf_noc_worker_busy(const RFNocWorker *worker);
typedef struct {
  RFMailJob *mail_job; /* caller frees after consuming the report */
  char session[RF_ID_SIZE];
  RFStatistics stats;
  size_t count;
} RFNocReport;
int rf_noc_worker_outcome(RFNocWorker *worker, char *out, size_t size, RFNocReport *report);
void rf_noc_worker_select(RFNocWorker *worker, RFModule module, const char *thread);
unsigned rf_noc_worker_revision(RFNocWorker *worker);
/* Also changes when backfill retires a source outside the selected history. */
unsigned rf_noc_worker_photo_revision(RFNocWorker *worker);
unsigned rf_noc_worker_pack_revision(RFNocWorker *worker);
int rf_noc_bunk_eligible(const RFNocWorker *worker);
/* Fail closed even while a busy database defers the durable invalidation. */
int rf_noc_bunk_revoked(RFNocWorker *worker);
/* Latest-only navigation mailbox. A NULL request cancels pending reads. */
void rf_noc_worker_link(RFNocWorker *worker,const RFRoute *route);
int rf_noc_link_result(RFNocWorker *worker);
/* One consistent worker snapshot. Success times are Unix seconds this run. */
typedef struct { int state; int64_t success; } RFSyncRow;
typedef struct {
  RFSyncRow floor, mess, mail, history, rec, bunk;
  int bunk_eligible, bunk_disabled;
  unsigned rec_revision, rec_body_revision;
  int rec_absent;
  int selected, stopped, refreshing, backfilling, hydrating, rec_hydrating;
  int queued, unknown, failed, counts_missing;
  RFChatAssetCounts chat;
  int chat_counts_missing;
} RFSyncStatus;
static inline int rf_chat_downloading(const RFSyncStatus *s)
{ return s->chat.photos.pending || s->chat.received.pending || s->chat.packs.pending; }
typedef enum { RF_SYNC_OK, RF_SYNC_BUSY, RF_SYNC_WARN, RF_SYNC_STOP } RFSyncLevel;
RFSyncLevel rf_sync_level(const RFSyncStatus *status);
RFSyncStatus rf_noc_status(RFNocWorker *worker);
void rf_noc_refresh(RFNocWorker *worker);

/* Request/ready tag only. The viewer shares the -1 URL, disk row and grant
 * with the bubble but keeps a separate full-resolution texture. */
/* RF_POD_PREVIEW distinguishes only the decoded list texture; both sizes
 * read the same authorized part -1 asset. */
enum { RF_PHOTO_FULL = -5, RF_POD_PREVIEW = -6 };

/* Replace queued lookahead on a new viewport. Speculation is disk-only;
 * a matching visible request promotes a miss to the normal sync path. */
void rf_noc_worker_podcast_reset(RFNocWorker *worker);
int rf_noc_worker_podcast_ahead(RFNocWorker *worker,const char *thread,const char *event);

/* Artwork pipeline for MESS media. The UI enqueues bounded requests for the
 * visible window (part < 0 is the whole-message attachment). A dedicated
 * decoder serves cached chat photos; sync owns misses and all HTTP. The
 * render loop takes ownership of each returned RGBA buffer. */
int rf_noc_worker_media_request(RFNocWorker *worker, const char *thread,
                                const char *event, int part);
/* LINE pack preview variant: enqueues one (room, pack, asset) preview under
 * the "pack:" event prefix (parts.h) through the same bounded rings; the
 * worker fetches /api/mess/line-packs/media and decodes it off-thread. The
 * picker reaps the ready buffer into its own bounded texture cache. */
int rf_noc_worker_pack_media_request(RFNocWorker *worker, const char *room,
                                     const char *pack, const char *asset);
/* Millisecond timestamps for a local cache hit only, with no asset IDs. */
typedef struct {
  uint32_t queued, started, read, decoded, ready;
  int cached, thumbnail;
} RFPhotoTiming;

/* Transfers the decoded buffer to the caller. A positive photo_source
 * identifies the committed MESS source even for a failed decode. */
int rf_noc_worker_media_take(RFNocWorker *worker, char *thread, char *event,
                             int *part, unsigned char **rgba, int *width,
                             int *height, int64_t *photo_source, RFPhotoTiming *timing);
/* Build the worker's artwork fetch path for one enqueued request; part < 0
 * omits the part index. An event with the "pack:" prefix (parts.h) builds
 * the LINE pack-media path instead, ignoring part. Returns the path length,
 * or 0 on truncation or a malformed pack event. */
size_t rf_media_request_path(char *out, size_t cap, const char *thread,
                             const char *event, int part);
void rf_noc_worker_close(RFNocWorker *worker);
#endif
