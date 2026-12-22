#ifndef RF_NOC_OUTBOX_H
#define RF_NOC_OUTBOX_H
#include "noc_sync.h"

/* These APIs are intentionally limited to an explicitly trusted loopback fixture. */
int rf_noc_outbox_init(RFStore *db);
int rf_noc_can_queue(RFStore *db, RFModule module, const char *thread);
int rf_noc_queue(RFStore *db, RFModule module, const char *thread, const char *text);
typedef enum { RF_NOC_REPLY, RF_NOC_STEER, RF_NOC_PROMPT } RFNocCompose;
int rf_noc_queue_floor_action(RFStore *db, RFNocCompose action, const char *session,
                             const char *request, const char *agent, const char *text);
int rf_noc_dispatch(const RFNoc *noc, RFStore *db);
#endif
