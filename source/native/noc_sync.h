#ifndef RF_NOC_SYNC_H
#define RF_NOC_SYNC_H
#include "noc_transport.h"
#include "store.h"

/* Worker-only, one SQLite connection per owner. Return true on success. */
int rf_noc_floor(const RFNoc *noc, RFStore *db);
int rf_noc_mess(const RFNoc *noc, RFStore *db);
int rf_noc_history(const RFNoc *noc, RFStore *db, RFModule module, const char *id);
/* Bounded statistics snapshot for one session; get reads it back for the UI. */
int rf_noc_statistics(const RFNoc *noc, RFStore *db, const char *key);
int rf_noc_statistics_get(RFStore *db, const char *key, char *out, size_t size);
#endif
