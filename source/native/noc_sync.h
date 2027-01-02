#ifndef RF_NOC_SYNC_H
#define RF_NOC_SYNC_H
#include "noc_transport.h"
#include "store.h"
#include "mail.h"
#include "destination.h"
#include "helm_date.h"
/* One worker-only GET. 2 staged, 1 published, 0 current, -1 retry,
 * -2 disabled, -3 revoked. Zone must identify the device localtime zone. */
int rf_bunk_sync(const RFNoc *noc, RFStore *store, RFCivil today, const char *zone);
/* Worker variant: caller must hide and purge on -2/-3, in that order. */
int rf_bunk_sync_step(const RFNoc *noc, RFStore *store, RFCivil today, const char *zone);
int rf_bunk_invalidate(RFStore *store);
int rf_noc_resolve(const RFNoc *noc, RFStore *db, const RFRoute *route, int continuation);
/* One bounded manifest, metadata or body operation; -1 failed, 0 idle, >0 committed. */
int rf_mail_step(const RFNoc *noc, RFStore *db, int manifest);
/* Startup-only: SQLITE_OK when the REC schema and its projection are ready. */
int rf_rec_init(RFStore *db);
/* A paint-scheduling hint only. Connected startup must still run all migrations. */
int rf_rec_list_indexed(RFStore *db);
/* -2 absent, -1 stale, 0 unchanged, 1 applied, 2 more metadata. */
int rf_rec_step(const RFNoc *noc, RFStore *db, int catalog, const char *selected);
int rf_rec_queue(RFStore *db, const char *id, int read, const char *scope_cursor);
/* Internal to the REC sync/outbox. The caller owns the write transaction. */
int rf_rec_retire(RFStore *db);
int rf_rec_mark_scope(RFStore *db,const char *scope,const char *op,int seen);
int rf_rec_reject_read(RFStore *db,const char *op);
int rf_rec_podcast_order(RFStore *db);
int rf_rec_cursor_valid(const char *cursor,int continuation);
void rf_mail_parts(RFStore *,const RFMailQuery *,RFMailDocument *);
sqlite3_stmt *rf_mail_cached(RFStore *db, const RFMailQuery *q);
int rf_noc_mail(const RFNoc *noc, RFStore *db, const RFMailQuery *q);
/* Worker: hydrate thread members by their returned native mailbox/id pairs.
 * RFMailQuery.thread selects a one-based position under (account,key);
 * the member's mailbox/id, not the root key, resolves its body. */
int rf_noc_mail_thread(const RFNoc *, RFStore *, const char *account,const char *id);
void rf_noc_mail_action(const RFNoc *noc, RFStore *db, RFMailJob *job);
#include "statistics.h"
#include "floor_operator.h"
int rf_floor_live(const RFNoc *,RFStore *,const char *selection);
int rf_floor_view(const RFNoc *,RFStore *,const char *session,int tip,int hide_errors,int usage);
int rf_floor_config(const RFNoc *,RFStore *);
int rf_floor_responses(const RFNoc *,RFStore *,const char *session,int offset);
int rf_noc_dashboard(RFStore *db, const char *key, RFStatistics *stats);

typedef enum {
  RF_ACTION_FAILED = 0, RF_ACTION_ACCEPTED, RF_ACTION_UNKNOWN, RF_ACTION_REJECTED
} RFActionOutcome;

/* Worker-only, one SQLite connection per owner. Return true on success. */
enum { RF_UNAUTHORIZED = -3, RF_OFFLINE = -2, RF_STALE = -1, RF_CONNECTING = 0, RF_CURRENT = 1 };
int rf_noc_poll(const RFNoc *noc, RFStore *db, RFModule module, const char *detail);
int rf_noc_floor(const RFNoc *noc, RFStore *db);
int rf_noc_roots(const RFNoc *noc, RFStore *db);
int rf_store_roots(RFStore *db, RFRoots *roots);
int rf_noc_mess(const RFNoc *noc, RFStore *db);
/* more means the page committed with a continuation in the fair queue. */
typedef struct { RFModule module; char id[RF_ID_SIZE]; int more; } RFHistoryChange;
/* Try one due history page. Returns nonzero if a request was attempted. */
int rf_noc_backfill(const RFNoc *noc, RFStore *db, int64_t now, RFHistoryChange *change);
int rf_noc_schedule_group(RFStore *,const char *root);
int rf_noc_backfill_selected(const RFNoc *,RFStore *,int64_t,RFHistoryChange *,const char *root);
int rf_noc_refresh_head(const RFNoc *noc, RFStore *db, RFModule module, const char *id);
int rf_noc_history(const RFNoc *noc, RFStore *db, RFModule module, const char *id);
/* Bounded statistics snapshot for one session; get reads it back for the UI. */
int rf_noc_statistics(const RFNoc *noc, RFStore *db, const char *key);
/* One-shot action POST; maps HTTP status to the web client's outcome rules
 * (2xx accepted, 502/504 outcome unknown, else rejected). */
int rf_noc_mess_read(const RFNoc *noc, RFStore *db, const char *room, const char *event);
int rf_noc_action(const RFNoc *noc, const char *kind, const char *path,
                  const char *json);
/* LINE pack catalog and assets for one room. Worker-only: these fetch the
 * NOC mess.packs routes and stage the result into SQLite (store.h) so the
 * compose picker reads committed state only. Ids are validated against the
 * send-contract charsets (parts.h) before anything is bound. */
int rf_noc_packs(const RFNoc *noc, RFStore *db, const char *room);
int rf_noc_pack_assets(const RFNoc *noc, RFStore *db, const char *room,
                       const char *pack);
/* Import a pack the user already owns, privately, through the gated POST the
 * NOC web layer enforces (same-origin + x-refainery-request: mess-packs +
 * exactly two JSON keys). A completed import refreshes the room catalog. Maps
 * HTTP status with the same outcome rules as rf_noc_action. */
int rf_noc_import_pack(const RFNoc *noc, RFStore *db, const char *room,
                       const char *pack);
int rf_noc_tier(RFStore *db, const char *key);
int rf_noc_chat_older(RFStore *db,const char *key);
int rf_noc_change_tier(const RFNoc *noc, RFStore *db, const char *key, int tier);
/* Flatten the stored statistics projection into bounded UI lines. */
int rf_noc_statistics_render(RFStore *db, const char *key, char lines[][128],
                             size_t max);
#endif
