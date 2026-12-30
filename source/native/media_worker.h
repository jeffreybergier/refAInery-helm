#ifndef RF_MEDIA_WORKER_H
#define RF_MEDIA_WORKER_H
#include "media_store.h"
#include "noc_assets.h"
#include "noc_platform.h"
#include "destination.h"
typedef struct RFMediaWorker RFMediaWorker;
typedef enum { RF_MEDIA_CONNECTING, RF_MEDIA_CURRENT, RF_MEDIA_STALE_REMOTE,
               RF_MEDIA_REC_UNAVAILABLE } RFMediaConnection;
typedef struct {
  uint64_t revision, catalog_revision; /* membership changes only on catalog publication */
  RFMediaConnection connection;
  RFMediaAccess access;
  int catalog_ready; /* projection schema and cached access have both been loaded */
  int device_ready; /* worker has revalidated the local index this foreground */
  RFMediaUsage usage;
  RFMediaResult error, device_error;
  int64_t catalog_success;
  int queued, failed, paused;
  RFArtworkCounts artwork;
  int artwork_error;
} RFMediaWorkerStatus;
typedef struct { uint64_t ticket; RFMediaResult result; char intent[RF_MEDIA_ID_CAP]; } RFMediaOutcome;
/* The owning client must initialize the profile's RFStore before opening. */
RFMediaResult rf_media_worker_open(RFMediaWorker **, const RFNocProfile *,
    const char *profile_namespace);
RFMediaResult rf_media_worker_post(RFMediaWorker *, const RFMediaRequest *, uint64_t *ticket);
/* On the originating thread and before enqueueing; never use for a replay
 * of an already queued event. The worker still validates the play chain. */
void rf_media_worker_capture_view(RFMediaStore *, RFMediaObservation *);
RFMediaResult rf_media_worker_observe(RFMediaWorker *, const RFMediaObservation *);
/* Report a definitive preparation failure for an exact local representation. */
RFMediaResult rf_media_worker_local_failure(RFMediaWorker *, const RFMediaCopy *, RFMediaResult);
void rf_media_worker_link(RFMediaWorker *, uint64_t generation, const RFRoute *);
RFMediaResult rf_media_worker_link_result(RFMediaWorker *, uint64_t generation);
void rf_media_worker_refresh(RFMediaWorker *);
void rf_media_worker_foreground(RFMediaWorker *, int foreground);
RFMediaWorkerStatus rf_media_worker_status(RFMediaWorker *);
RFMediaResult rf_media_worker_take(RFMediaWorker *, RFMediaOutcome *);
RFMediaResult rf_media_worker_artwork(RFMediaWorker *, const RFMediaKey *);
RFMediaResult rf_media_worker_artwork_take(RFMediaWorker *, RFMediaKey *,
    unsigned char **rgba, int *width, int *height, RFMediaResult *);
void rf_media_worker_stop(RFMediaWorker *);
RFMediaResult rf_media_worker_close(RFMediaWorker *);
#endif
