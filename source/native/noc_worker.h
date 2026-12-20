#ifndef RF_NOC_WORKER_H
#define RF_NOC_WORKER_H
#include "store.h"

typedef struct RFNocWorker RFNocWorker;
/* Missing profile means synthetic mode (0); malformed profile is an error (-1). */
int rf_noc_worker_config(RFNocWorker **out, const char *prefs, char *db, size_t size);
int rf_noc_worker_start(RFNocWorker *worker);
int rf_noc_worker_writable(const RFNocWorker *worker);
void rf_noc_worker_select(RFNocWorker *worker, RFModule module, const char *thread);
unsigned rf_noc_worker_revision(RFNocWorker *worker);
void rf_noc_worker_close(RFNocWorker *worker);
#endif
