#ifndef RF_NOC_OUTBOX_H
#define RF_NOC_OUTBOX_H
#include "noc_sync.h"

/* Shared by authenticated NOC clients. Targets and server policy govern actions. */
/* Startup-only: returns a SQLite result code, preserved across rollback. */
int rf_noc_outbox_upgrade(RFStore *db);
int rf_noc_outbox_init(RFStore *db);
/* Only a confirmed failure in this conversation may be retried or discarded. */
int rf_noc_failed_send(RFStore *db, RFModule module, const char *thread,
                       const char *operation, int discard);
int rf_noc_queue_goal(RFStore *db, const char *text, const RFRoots *options);
int rf_goal_save(RFStore *db, const RFRoots *options);
void rf_noc_project_art(RFSend *send);
int rf_noc_can_queue(RFStore *db, RFModule module, const char *thread);
/* `artwork` is a flat-encoded selection (see parts.h) or NULL/"" for a plain
 * send. A MESS selection is validated against the exact `text` before the
 * outbox entry is committed; the wire JSON array is persisted with it. */
int rf_noc_queue_draft(RFStore *db, RFModule module, const char *thread,
                       const char *text, const char *artwork, const char *draft);
int rf_noc_queue(RFStore *db, RFModule module, const char *thread, const char *text,
                 const char *artwork);
typedef enum { RF_NOC_REPLY, RF_NOC_STEER, RF_NOC_PROMPT } RFNocCompose;
int rf_noc_queue_floor_action(RFStore *db, RFNocCompose action, const char *session,
                             const char *request, const char *agent, const char *text);
int rf_noc_dispatch(const RFNoc *noc, RFStore *db);
int rf_noc_dispatch_current(const RFNoc *,RFStore *,void (*)(void *),void *,int floor_current,int mess_current);
/* Notify after committing the sending state, before blocking on transport. */
int rf_noc_dispatch_notify(const RFNoc *noc, RFStore *db, void (*notify)(void *), void *context, int floor_current);
#endif
