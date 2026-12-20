#ifndef RF_NOC_SYNC_H
#define RF_NOC_SYNC_H
#include "noc_transport.h"
#include "store.h"

typedef enum {
  RF_ACTION_FAILED = 0, RF_ACTION_ACCEPTED, RF_ACTION_UNKNOWN, RF_ACTION_REJECTED
} RFActionOutcome;

/* Worker-only, one SQLite connection per owner. Return true on success. */
int rf_noc_floor(const RFNoc *noc, RFStore *db);
int rf_noc_mess(const RFNoc *noc, RFStore *db);
int rf_noc_history(const RFNoc *noc, RFStore *db, RFModule module, const char *id);
/* Bounded statistics snapshot for one session; get reads it back for the UI. */
int rf_noc_statistics(const RFNoc *noc, RFStore *db, const char *key);
/* One-shot action POST; maps HTTP status to the web client's outcome rules
 * (2xx accepted, 502/504 outcome unknown, else rejected). */
int rf_noc_action(const RFNoc *noc, const char *kind, const char *path,
                  const char *json);
int rf_noc_statistics_get(RFStore *db, const char *key, char *out, size_t size);
/* Flatten the stored statistics projection into bounded UI lines. */
int rf_noc_statistics_render(RFStore *db, const char *key, char lines[][128],
                             size_t max, size_t *out);
#endif
