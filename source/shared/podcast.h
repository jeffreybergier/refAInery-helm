#ifndef RF_PODCAST_H
#define RF_PODCAST_H
#include "store.h"

/* Returns nonzero once the durable intention commits for this cache.
 * checkpoint uses position_ms; enqueue/remove/move use the observed
 * rec_pod_state.version (never silently rebased); move inserts before
 * before_id (empty means tail).
 * Position in rec_podcasts is confirmed; ordinal and rec_visible.seen can
 * reflect pending intentions. No action starts or seeks a media session. */
int rf_podcast_checkpoint(RFStore *db,const char *id,int64_t position_ms,int64_t duration_ms);
int rf_podcast_queue(RFStore *db,const char *id,const char *action,int64_t position_ms,
                     int64_t queue_version,const char *before_id);
#endif
