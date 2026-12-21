#ifndef RF_STORE_H
#define RF_STORE_H

#include <sqlite3.h>
#include <stddef.h>
#include <stdint.h>

#define RF_ID_SIZE 1025
#define RF_SMALL_SIZE 65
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
  char provider[RF_SMALL_SIZE];
  char kind[RF_SMALL_SIZE];
  int unread;
} RFThread;
typedef struct {
  RFKey key;
  char id[RF_ID_SIZE];
  char author[RF_TITLE_SIZE];
  char text[RF_TEXT_SIZE];
  int edited;
  int redacted;
  char thread_root[RF_ID_SIZE];
  char media_kind[RF_SMALL_SIZE];
  char media_name[RF_TITLE_SIZE];
  int media_available;
  /* Flat-encoded message parts and reply target; see parts.h. */
  char parts[RF_TEXT_SIZE];
  char reply_to[RF_ID_SIZE];
} RFEntry;
/* One MESS reaction on a message (NOC mess.relations, kind 'reactions').
 * The worker fetches these off-thread and stages them with history; views
 * read them back from committed SQLite state only. */
typedef struct {
  char id[RF_ID_SIZE];        /* reaction (annotation) event id */
  char sender[RF_TITLE_SIZE]; /* Matrix user who reacted */
  char key[RF_SMALL_SIZE];    /* emoji / annotation key */
} RFReaction;
/* FLOOR session projection row (NOC sessions feed object). */
typedef struct {
  char key[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  int64_t modified;
  int unread;
  char cwd[RF_TITLE_SIZE];
  char goal[RF_TITLE_SIZE];
  char prompt[RF_TITLE_SIZE];
  char answer[RF_TITLE_SIZE];
  char m_status[RF_SMALL_SIZE];
  char m_kind[RF_SMALL_SIZE];
  char m_agent[RF_SMALL_SIZE];
  char m_run[RF_OPERATION_SIZE];
  char m_request[RF_OPERATION_SIZE];
  int is_root;
  int depth;
  char j_status[RF_SMALL_SIZE];
  char j_root[RF_SMALL_SIZE];
  char j_priority[RF_SMALL_SIZE];
  int cancel;
  char j_received[RF_SMALL_SIZE];
  char d_first[RF_SMALL_SIZE];
  char d_last[RF_SMALL_SIZE];
} RFSession;
/* Durable run request (NOC requests array). */
typedef struct {
  char id[RF_OPERATION_SIZE];
  char status[RF_SMALL_SIZE];
  int cancel;
  char received[RF_SMALL_SIZE];
  char run[RF_OPERATION_SIZE];
  char goal[RF_TITLE_SIZE];
  char root[RF_SMALL_SIZE];
  char priority[RF_SMALL_SIZE];
} RFRequest;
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
/* Optional stage tracer for boot diagnostics; NULL in normal runs. */
extern void (*rf_store_trace)(const char *stage);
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
/* Provider (service) filtered conversation windows. A NULL or empty
 * provider means no filter. Counts stay immediate and windows keep the
 * bounded OFFSET/LIMIT shape with the same time DESC, id DESC tie
 * breakers, so the list view can filter from committed state only. */
int rf_store_thread_count_service(RFStore *store, RFModule module,
                                  const char *provider, long *count);
int rf_store_threads_at_service(RFStore *store, RFModule module,
                                const char *provider, long offset,
                                RFThread *rows, size_t limit, size_t *count);
/* Additive user preferences (key/value), durable across restarts. Keys are
 * short names such as "mess.service"; a missing key reads back empty. */
int rf_store_pref_set(RFStore *store, const char *key, const char *value);
int rf_store_pref_get(RFStore *store, const char *key, char *out, size_t cap);
int rf_store_entries_at(RFStore *store, RFModule module, const char *thread,
                        long offset, RFEntry *rows, size_t limit,
                        size_t *count);
/* Reactions are keyed per message; the worker upserts them inside the history
 * transaction and clears an entry's reactions before re-staging so removals
 * propagate. Reads are index-local window fetches for the render loop. */
int rf_store_reaction(RFStore *store, RFModule module, const char *thread,
                      const char *entry, const char *id, const char *sender,
                      const char *key);
int rf_store_reactions_clear(RFStore *store, RFModule module,
                             const char *thread, const char *entry);
int rf_store_reactions_at(RFStore *store, RFModule module, const char *thread,
                          const char *entry, RFReaction *rows, size_t limit,
                          size_t *count);
int rf_store_reaction_count(RFStore *store, RFModule module,
                            const char *thread, const char *entry, long *count);
/* Thread replies (NOC mess.relations, kind 'thread'): the replies under one
 * root message. Keyed per (module,thread,root) with the reply event id, so
 * counts and windows stay index-local; the worker upserts them inside the
 * history transaction and clears a root's replies before re-staging so
 * removals propagate. Window rows reuse RFEntry (key/author/text only). */
int rf_store_thread_reply(RFStore *store, RFModule module, const char *thread,
                          const char *root, const char *id, int64_t time,
                          const char *author, const char *body);
int rf_store_thread_replies_clear(RFStore *store, RFModule module,
                                  const char *thread, const char *root);
int rf_store_thread_replies_at(RFStore *store, RFModule module,
                               const char *thread, const char *root,
                               long offset, RFEntry *rows, size_t limit,
                               size_t *count);
int rf_store_thread_reply_count(RFStore *store, RFModule module,
                                const char *thread, const char *root,
                                long *count);
int rf_store_session(RFStore *store, const RFSession *session);
int rf_store_session_drop(RFStore *store, const char *key);
int rf_store_sessions_all(RFStore *store, RFSession *rows, size_t limit,
                          size_t *count);
int rf_store_request(RFStore *store, const RFRequest *request);
int rf_store_requests_all(RFStore *store, RFRequest *rows, size_t limit,
                          size_t *count);
int rf_store_entry_meta(RFStore *store, RFModule module, const char *thread,
                        const char *id, int edited, int redacted,
                        const char *thread_root, const char *media_kind,
                        const char *media_name, int media_available,
                        const char *parts, const char *reply_to);
int rf_store_thread_meta(RFStore *store, RFModule module, const char *id,
                         const char *provider, const char *kind, int unread);
int rf_store_cursor_get(RFStore *store, RFModule module, char *out);
int rf_store_cursor_set(RFStore *store, RFModule module, const char *cursor);
int rf_store_send(RFStore *store, const RFSend *send);
int rf_store_send_state(RFStore *store, const char *operation,
                        RFSendState previous, RFSendState next);
int rf_store_outbox(RFStore *store, RFModule module, const char *thread,
                    RFSend *rows, size_t limit, size_t *count);
/* Reply inspector lookup: one committed entry by primary key
 * (module,thread,id). *found is set to 0 when the row is absent, e.g. a
 * reply target whose history page is not cached yet. */
int rf_store_entry_get(RFStore *store, RFModule module, const char *thread,
                       const char *id, int *found, RFEntry *out);

#endif
