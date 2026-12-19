#ifndef RF_STORE_H
#define RF_STORE_H

#include <sqlite3.h>
#include <stddef.h>
#include <stdint.h>

#define RF_ID_SIZE 1025
#define RF_TITLE_SIZE 513
#define RF_TEXT_SIZE 3073
#define RF_CURSOR_SIZE 1025
#define RF_OPERATION_SIZE 129
#define RF_PAGE_MAX 64

typedef enum { RF_MESS = 1, RF_FLOOR = 2 } RFModule;
typedef enum { RF_QUEUED, RF_SENDING, RF_UNKNOWN, RF_ACCEPTED, RF_FAILED } RFSendState;
typedef struct { sqlite3 *db; } RFStore;
typedef struct { int64_t time; char id[RF_ID_SIZE]; } RFKey;
typedef struct {
  RFKey key;
  char id[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
} RFThread;
typedef struct {
  RFKey key;
  char id[RF_ID_SIZE];
  char author[RF_TITLE_SIZE];
  char text[RF_TEXT_SIZE];
} RFEntry;
typedef struct {
  RFModule module;
  RFSendState status;
  int64_t created;
  char operation[RF_OPERATION_SIZE];
  char thread[RF_ID_SIZE];
  char text[RF_TEXT_SIZE];
} RFSend;

/* Own this connection from one worker. Inputs are borrowed through return.
 * Results are copied to caller arrays; no SQLite pointer escapes a call.
 * Return SQLite status codes. Ignore output after a non-OK result. */
int rf_store_open(RFStore *store, const char *path);
void rf_store_close(RFStore *store);
int rf_store_begin(RFStore *store);
int rf_store_commit(RFStore *store);
int rf_store_rollback(RFStore *store);
int rf_store_thread(RFStore *store, RFModule module, const char *id,
                    int64_t time, const char *title);
int rf_store_entry(RFStore *store, RFModule module, const char *thread,
                   const char *id, int64_t time, const char *author,
                   const char *text);
/* Row counts are immediate; windows are virtualized fetches (OFFSET/LIMIT)
 * so the UI can load only the cells it is about to show, UITableView-style. */
int rf_store_thread_count(RFStore *store, RFModule module, long *count);
int rf_store_entry_count(RFStore *store, RFModule module, const char *thread,
                         long *count);
int rf_store_threads_at(RFStore *store, RFModule module, long offset,
                        RFThread *rows, size_t limit, size_t *count);
int rf_store_entries_at(RFStore *store, RFModule module, const char *thread,
                        long offset, RFEntry *rows, size_t limit,
                        size_t *count);
int rf_store_cursor_get(RFStore *store, RFModule module, char *out);
int rf_store_cursor_set(RFStore *store, RFModule module, const char *cursor);
int rf_store_send(RFStore *store, const RFSend *send);
int rf_store_send_state(RFStore *store, const char *operation,
                        RFSendState previous, RFSendState next);
int rf_store_outbox(RFStore *store, RFModule module, const char *thread,
                    RFSend *rows, size_t limit, size_t *count);

#endif
