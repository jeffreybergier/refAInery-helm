#ifndef RF_NOC_WORKER_H
#define RF_NOC_WORKER_H
#include "store.h"

typedef struct RFNocWorker RFNocWorker;
/* Missing profile means synthetic mode (0); malformed profile is an error (-1). */
int rf_noc_worker_config(RFNocWorker **out, const char *prefs, char *db, size_t size);
int rf_noc_worker_start(RFNocWorker *worker);
int rf_noc_worker_writable(const RFNocWorker *worker);
/* Enqueue one action; "statistics" takes the session key as path. */
int rf_noc_worker_action(RFNocWorker *worker, const char *kind, const char *path,
                         const char *json);
int rf_noc_worker_busy(const RFNocWorker *worker);
int rf_noc_worker_outcome(RFNocWorker *worker, char *out, size_t size);
void rf_noc_worker_select(RFNocWorker *worker, RFModule module, const char *thread);
unsigned rf_noc_worker_revision(RFNocWorker *worker);
/* Artwork pipeline for MESS media. The UI enqueues bounded requests for the
 * visible window (part < 0 is the whole-message attachment); the worker
 * fetches and decodes off-thread; the render loop reaps ready RGBA slots
 * and frees them after uploading. Duplicates and overflow are dropped. */
int rf_noc_worker_media_request(RFNocWorker *worker, const char *thread,
                                const char *event, int part);
int rf_noc_worker_media_take(RFNocWorker *worker, char *thread, char *event,
                             int *part, unsigned char **rgba, int *width,
                             int *height);
/* Build the worker's artwork fetch path for one enqueued request; part < 0
 * omits the part index. Returns the path length, or 0 on truncation. */
size_t rf_media_request_path(char *out, size_t cap, const char *thread,
                             const char *event, int part);
void rf_noc_worker_close(RFNocWorker *worker);
#endif
