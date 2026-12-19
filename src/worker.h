#ifndef RF_WORKER_H
#define RF_WORKER_H

#include "store.h"

#define RF_WINDOW_PAGE 48
#define RF_WINDOW_OUTBOX 8

typedef enum { RF_LOAD_LIST, RF_LOAD_DETAIL, RF_COMPOSE } RFAction;
typedef struct {
  unsigned serial;
  RFAction action;
  RFModule module;
  int older;
  RFKey before;
  char thread[RF_ID_SIZE];
  char text[RF_TEXT_SIZE];
} RFRequest;
typedef struct {
  unsigned serial;
  RFAction action;
  int result;
  size_t count, pending_count;
  union {
    RFThread threads[RF_WINDOW_PAGE];
    RFEntry entries[RF_WINDOW_PAGE];
  } rows;
  RFSend pending[RF_WINDOW_OUTBOX];
} RFPage;

typedef struct RFWorker RFWorker;

/* Opens a synthetic preview store on a dedicated SDL thread. The UI thread
 * alone submits/takes results. Caller frees taken pages with free(). */
RFWorker *rf_worker_start(const char *path);
int rf_worker_submit(RFWorker *worker, const RFRequest *request);
RFPage *rf_worker_take(RFWorker *worker);
void rf_worker_stop(RFWorker *worker);

#endif
