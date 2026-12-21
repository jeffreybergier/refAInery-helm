#ifndef RF_NOC_OUTBOX_H
#define RF_NOC_OUTBOX_H
#include "noc_sync.h"

/* These APIs are intentionally limited to an explicitly trusted loopback fixture. */
int rf_noc_outbox_init(RFStore *db);
int rf_noc_can_queue(RFStore *db, RFModule module, const char *thread);
/* `artwork` is a flat-encoded selection (see parts.h) or NULL/"" for a plain
 * send. A MESS selection is validated against the exact `text` before the
 * outbox entry is committed; the wire JSON array is persisted with it. */
int rf_noc_queue(RFStore *db, RFModule module, const char *thread, const char *text,
                 const char *artwork);
int rf_noc_dispatch(const RFNoc *noc, RFStore *db);
#endif
