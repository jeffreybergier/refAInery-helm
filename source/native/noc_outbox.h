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
typedef enum { RF_NOC_REPLY, RF_NOC_STEER, RF_NOC_PROMPT } RFNocCompose;
int rf_noc_queue_floor_action(RFStore *db, RFNocCompose action, const char *session,
                             const char *request, const char *agent, const char *text);
int rf_noc_dispatch_text(const RFNoc *noc, RFStore *db);
int rf_noc_dispatch(const RFNoc *noc, RFStore *db);
#endif
