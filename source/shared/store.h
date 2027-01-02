#ifndef RF_STORE_H
#define RF_STORE_H

#include <sqlite3.h>
#include <stddef.h>
#include <stdint.h>

#define RF_STORE_BUSY_MS 500
#define RF_ID_SIZE 1025
#define RF_SMALL_SIZE 65
#define RF_TITLE_SIZE 513
#define RF_ROOT_LIMIT 32
typedef struct {
  char id[129], name[RF_TITLE_SIZE];
  uint32_t roots;
  unsigned supported;
  int base, level;
} RFThinkingRole;
#define RF_ROLE_LIMIT 64
typedef struct {
  int count, selected, priority, bound, nroles;
  char ids[RF_ROOT_LIMIT][129], names[RF_ROOT_LIMIT][RF_TITLE_SIZE];
  RFThinkingRole roles[RF_ROLE_LIMIT];
} RFRoots;
#define RF_TEXT_SIZE 3073
/* New FLOOR goals only. Keep chat rows and transcript caches small. */
#define RF_GOAL_LIMIT 65536
/* Largest flat-encoded compose artwork selection (see parts.h): 16 entries of
 * pack(<=70) + asset(<=128) + offset, plus the NUL. */
#define RF_ART_SIZE 3328
/* LINE pack ids are "sticker-<1..20 digits>" or "emoji-<1..64 alnum>"; asset
 * ids are [A-Za-z0-9_-]{1,128}. Sizes include the NUL. */
#define RF_PACK_ID_SIZE 80
#define RF_ASSET_ID_SIZE 136
#define RF_CURSOR_SIZE 1025
#define RF_OPERATION_SIZE 129
#define RF_PAGE_MAX 64

/* BUNK uses its own read-only replica, not the thread store or outbox. */
typedef enum { RF_MESS = 1, RF_FLOOR = 2, RF_REC = 3, RF_BUNK = 4 } RFModule;
typedef enum { RF_QUEUED, RF_SENDING, RF_UNKNOWN, RF_ACCEPTED, RF_FAILED } RFSendState;
typedef struct { sqlite3 *db; } RFStore;

enum { RF_JPEG=1, RF_PNG, RF_HEIC, RF_PHOTO_LIMIT=8388608, RF_PREVIEW_EDGE=1024 };
typedef struct {
  sqlite3_int64 key;
  int allowed,format,size,w,h;
  char provider[RF_ID_SIZE],account[RF_ID_SIZE];
} RFPhoto;
int rf_photo_format(const unsigned char *,size_t);
int rf_photo_lookup(RFStore *,const char *,RFPhoto *);
int rf_photo_save(RFStore *,const char *,const RFPhoto *,const void *,int,int,const void *,int,int);
int rf_photo_remove(RFStore *,const char *,const RFPhoto *);
int rf_photo_queue(RFStore *,const char *,const RFPhoto *);
/* Cache stamps are comparable only within the same scope and open store. */
typedef struct { sqlite3_int64 revision; int local, kind; } RFStoreVersion;
RFStoreVersion rf_store_version(RFStore *store);
RFStoreVersion rf_store_floor_version(RFStore *store);
int rf_store_same_version(RFStoreVersion a, RFStoreVersion b);
/* RECONNECT is a local mail projection, never a persisted wire state. */
typedef enum { RF_DOC_RECONNECT=-1, RF_DOC_STALE=0, RF_DOC_READY, RF_DOC_PENDING, RF_DOC_UNAVAILABLE,
               RF_DOC_OVERSIZED, RF_DOC_ATTACHMENT_ONLY } RFDocState;
/* Ordered presentation slots. Caller sqlite3_free's text; NULL denotes
 * structured art, not a loadable URL. Zero return ends the sequence. */
int rf_doc_piece(RFStore *, RFModule, const char *thread, const char *id,
                 int index, RFDocState *, char **text);
/* Visit the same contiguous, tier-authorized FLOOR pieces in one read.
 * Text is borrowed during the callback; NULL is a structured slot. */
typedef int (*RFDocPiece)(void *context, RFDocState state, const char *text);
int rf_doc_floor_pieces(RFStore *, const char *thread, const char *id,
                        RFDocPiece piece, void *context, int *count);
int rf_doc_mess_pieces(RFStore *, const char *thread, const char *id,
                       RFDocPiece piece, void *context, int *count);
enum { RF_DOC_REV_SIZE=65 };
/* Optional revision of the committed REC document, empty for legacy text. */
RFDocState rf_rec_doc_version(RFStore *,const char *id,const char *ref,char *revision);
RFDocState rf_rec_doc_state(RFStore *,const char *id,const char *ref);
int rf_rec_asset(RFStore *,const char *id,const char *ref,const char *asset);
typedef struct { int64_t time; char id[RF_ID_SIZE]; } RFKey;
typedef struct {
  RFKey key;
  char id[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char preview[RF_TITLE_SIZE];
  char provider[RF_SMALL_SIZE];
  char kind[RF_SMALL_SIZE];
  int unread;
  RFSendState outbox; /* RF_ACCEPTED means no recent outstanding send. */
} RFThread;
typedef struct {
  RFKey key;
  char id[RF_ID_SIZE];
  int from_me;
  int64_t occurred_ms; /* FLOOR chronology is still keyed by line and ordinal. */
  char card[24], context[RF_TITLE_SIZE];
  char origin[RF_SMALL_SIZE], speaker[2*RF_SMALL_SIZE+4];
  char actor[12], agent_ref[RF_SMALL_SIZE], part[48];
  char delegate[RF_SMALL_SIZE], delegate_key[RF_SMALL_SIZE];
  int failed;
  char author[RF_TITLE_SIZE];
  char text[RF_TEXT_SIZE];
  RFDocState doc_state;
  /* Literal preview: MESS sends up to 512 UTF-16 units, not 512 bytes. */
  char preview[512*3+1];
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

#define RF_BADGES 3
typedef struct {
  int seen, count, grouped;
  unsigned colors[RF_BADGES];
  char names[RF_BADGES][RF_TITLE_SIZE];
} RFChatFlag;
void rf_chat_flags(RFStore *,RFModule,const char *,const char *,const RFEntry *,size_t,RFChatFlag *);
/* Caller frees the full, plain-text reader list with sqlite3_free. */
char *rf_chat_readers(RFStore *,RFModule,const char *,const char *,const RFEntry *);
int rf_chat_read_token(RFStore *,const char *,char token[44]);
/* Compact FLOOR pages: visit contiguous authorized slots for the selected
 * rows. Text is borrowed; a rejected piece stops only its own card. */
#define RF_FLOOR_PREVIEW_BYTES 8192
typedef int (*RFFloorPreviewPiece)(void *, size_t row, RFDocState, const char *);
int rf_doc_floor_window(RFStore *, const char *thread, const RFEntry *, size_t count,
                        const unsigned char *wanted, RFFloorPreviewPiece, void *);
/* One MESS reaction on a message (NOC mess.relations, kind 'reactions').
 * The worker fetches these off-thread and stages them with history; views
 * read them back from committed SQLite state only. */
typedef struct {
  char id[RF_ID_SIZE];        /* reaction (annotation) event id */
  char sender[RF_TITLE_SIZE]; /* Matrix user who reacted */
  char key[RF_SMALL_SIZE];    /* emoji / annotation key */
} RFReaction;
#define RF_REACTION_LABEL 128
/* One committed top-level MESS page. Redactions have no summaries. */
void rf_store_mess_reactions(RFStore *, const char *thread, const RFEntry *rows,
                             size_t n, char (*labels)[RF_REACTION_LABEL]);
/* One LINE sticker/emoji pack in a MESS room's catalog (NOC mess.packs,
 * action 'list'). The worker fetches these off-thread and stages them; the
 * compose picker reads them back from committed SQLite state only. */
typedef struct {
  char id[RF_PACK_ID_SIZE];   /* pack id, e.g. "sticker-42" or "emoji-abc" */
  char kind[RF_SMALL_SIZE];   /* "sticker" or "emoji" */
  char name[RF_TITLE_SIZE];   /* human-readable pack name */
  int imported;               /* 1 once the pack is provisioned for the user */
  char status[RF_SMALL_SIZE]; /* account provisioning status, blank for older servers */
} RFPack;
int rf_pack_scope_valid(const char *scope);
int rf_store_pack_scope_set(RFStore *, const char *room, const char *scope, int mode);
/* Returns -1 for disabled artwork, 0 for LINE and 1 for standalone images. */
int rf_store_pack_scope(RFStore *, const char *room, char *scope); /* RF_ID_SIZE */
/* One asset (a single sticker or emoji) within a pack (NOC mess.packs,
 * action 'assets'). */
typedef struct {
  char id[RF_ASSET_ID_SIZE];  /* asset id, [A-Za-z0-9_-]{1,128} */
  char name[RF_TITLE_SIZE];   /* human-readable asset name */
} RFPackAsset;

/* One header unit, two units per grid row. Only materialize intersecting sections. */
typedef struct { int start, count; } RFSection;
int rf_store_sections(RFStore *, const char *room, const char *kind, int cols,
                      int first, int units, RFPack *, RFSection *, int *total);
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
  char m_parent[RF_SMALL_SIZE];
  int m_spawned, m_done; /* Coordinator totals, excluding the lead. */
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
  int has_entries; /* Local projection, never written to session metadata. */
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
  char pack[RF_PACK_ID_SIZE], asset[RF_ASSET_ID_SIZE];
  size_t byte;
  int sticker;
} RFSendArt;

typedef struct {
  RFModule module;
  RFSendState status;
  int64_t created;
  char operation[RF_OPERATION_SIZE];
  char thread[RF_ID_SIZE];
  char text[RF_TEXT_SIZE];
  /* Wire JSON artwork array built by parts.h rf_artwork_json (pack/asset ids
   * are JSON-safe), empty for a plain send. A MESS send with artwork may carry
   * empty text (a standalone sticker). */
  char artwork[RF_ART_SIZE];
  /* Display-only projection; never used for dispatch or reconciliation. */
  int photo;
  RFSendArt art[16];
  size_t art_n;
} RFSend;

/* Own this connection from one worker. Inputs are borrowed through return.
 * Results are copied to caller arrays; no SQLite pointer escapes a call.
 * Return SQLite status codes. Ignore output after a non-OK result. */
/* Optional stage tracer for boot diagnostics; NULL in normal runs. */
extern void (*rf_store_trace)(const char *stage);
int rf_store_open(RFStore *store, const char *path);
/* Do not wait for locks during schema setup. A successfully opened
 * connection has the usual busy timeout for subsequent operations. */
int rf_store_open_nowait(RFStore *store, const char *path);
/* Open a secondary connection after the owner initialized the core schema.
 * Uses the existing journal mode and never runs schema setup or migrations. */
int rf_store_connect(RFStore *store,const char *path);
void rf_store_close(RFStore *store);
int rf_store_begin(RFStore *store);
int rf_store_commit(RFStore *store);
int rf_store_rollback(RFStore *store);
int rf_store_thread(RFStore *store, RFModule module, const char *id,
                    int64_t time, const char *title);
/* Full body on explicit open only. Caller owns the sqlite3_free allocation. */
char *rf_store_body(RFStore *store, RFModule module, const char *thread,
                    const char *root, const char *id);
/* Like rf_store_body, with an empty token for an authorized leading FLOOR image. */
char *rf_store_reader_body(RFStore *, RFModule, const char *thread, const char *root, const char *id);
long rf_store_position(RFStore *store, RFModule module, const char *thread,
                       const char *root, const char *id, int newest);
int64_t rf_iso_ms(const char *text);
int rf_store_floor_card(RFStore *store, const char *thread, const char *id,
                        const char *kind, const char *context, int64_t ms, int failed);
int rf_store_owner(RFStore *store, const char *thread, const char *root, const char *id, int mine);
int rf_store_entry(RFStore *store, RFModule module, const char *thread,
                   const char *id, int64_t time, const char *author,
                   const char *text);
/* Row counts are immediate; windows are virtualized fetches (OFFSET/LIMIT)
 * so the UI can load only the cells it is about to show, UITableView-style. */
int rf_store_thread_count(RFStore *store, RFModule module, long *count);
int rf_store_room(RFStore *store,const char *id,RFThread *room);
int rf_group_contains(RFStore *store, const char *thread, const char *child);
int rf_group_schedule(RFStore *store,const char *root);
enum { RF_TIME_BINS=80 };
typedef struct { int64_t stamp,rowid; } RFEventRef;
typedef struct {
  RFEventRef *keys;
  long dated_start,dated_end;
  int newest;
  int64_t start,end;
  int bins[RF_TIME_BINS], peak, pending;
  long count;
} RFFloorTimeline;
int rf_group_index(RFStore *,const char *thread,int tier,int all,int newest,RFFloorTimeline *);
long rf_group_seek(const RFFloorTimeline *,int64_t stamp);
long rf_group_endpoint(RFStore *,const RFFloorTimeline *,const char *thread,int report);
long rf_group_part(RFStore *,const RFFloorTimeline *,const char *owner,int64_t line,const char *part);
long rf_group_position(RFStore *,const RFFloorTimeline *,const char *thread,const char *id);
int rf_group_window(RFStore *,const RFFloorTimeline *,const char *thread,
                    long offset, RFEntry *rows, size_t limit, size_t *count);
int rf_store_entry_count(RFStore *store, RFModule module, const char *thread,
                         long *count);
int rf_store_threads_at(RFStore *store, RFModule module, long offset,
                        RFThread *rows, size_t limit, size_t *count);
/* Provider (service) filtered conversation windows. A NULL or empty
 * provider means no filter. Counts stay immediate and windows keep the
 * bounded OFFSET/LIMIT shape with the same time DESC, id DESC tie
 * breakers, so the list view can filter from committed state only. */
typedef struct { int all, line, messages; } RFChatCounts;
int rf_store_chat_counts(RFStore *store, RFChatCounts *counts);
int rf_store_thread_count_service(RFStore *store, RFModule module,
                                  const char *provider, long *count);
int rf_store_threads_at_service(RFStore *store, RFModule module,
                                const char *provider, long offset,
                                RFThread *rows, size_t limit, size_t *count);
/* Additive user preferences (key/value), durable across restarts. Keys are
 * short names such as "mess.service"; a missing key reads back empty. */
typedef struct { char id[RF_ID_SIZE]; int inset; } RFReading;
int rf_store_reading(RFStore *store, RFModule module, const char *thread, RFReading *reading, int save);
int rf_store_pref_set(RFStore *store, const char *key, const char *value);
int rf_store_pref_get(RFStore *store, const char *key, char *out, size_t cap);
/* Per-conversation compose drafts: local client state keyed by
 * (module,thread), persisted so drafts survive restarts. An empty thread is
 * a valid key (the new-goal composer has no conversation yet). Text is
 * bounded by RF_TEXT_SIZE (RF_GOAL_LIMIT+1 for new goals); a missing draft
 * reads back empty. The composer reads exactly one row when it opens, so
 * navigation and scrolling stay index-local. */
int rf_store_compose_set(RFStore *, RFModule, const char *, const char *, const char *, const char *);
int rf_store_compose_get(RFStore *, RFModule, const char *, char *, size_t, char *, size_t, char *, size_t);
int rf_store_draft_set(RFStore *store, RFModule module, const char *thread,
                       const char *text);
int rf_store_draft_get(RFStore *store, RFModule module, const char *thread,
                       char *out, size_t cap);
int rf_store_draft_clear(RFStore *store, RFModule module, const char *thread);
int rf_store_entries_ordered(RFStore *store, RFModule module, const char *thread,
                             long offset, RFEntry *rows, size_t limit, size_t *count, int newest);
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
/* LINE pack catalogs and assets are staged per room by the NOC worker (never
 * on the render thread) and read back as bounded OFFSET/LIMIT windows. The
 * worker clears a room's (or a pack's) rows before re-staging inside one
 * transaction so removals propagate, mirroring the reactions pattern. */
int rf_store_pack(RFStore *store, const char *room, const RFPack *pack);
int rf_store_packs_clear(RFStore *store, const char *room);
int rf_store_pack_count(RFStore *store, const char *room, long *count);
int rf_store_packs_at(RFStore *store, const char *room, long offset,
                      RFPack *rows, size_t limit, size_t *count);
int rf_store_pack_asset(RFStore *store, const char *room, const char *pack,
                        const RFPackAsset *asset);
int rf_store_pack_assets_clear(RFStore *store, const char *room,
                               const char *pack);
int rf_store_pack_asset_count(RFStore *store, const char *room,
                              const char *pack, long *count);
int rf_store_pack_assets_at(RFStore *store, const char *room, const char *pack,
                            long offset, RFPackAsset *rows, size_t limit,
                            size_t *count);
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
int rf_store_roster(RFStore *store, const char *thread, RFSession **rows, size_t *count);
int rf_store_sessions_all(RFStore *store, RFSession *rows, size_t limit,
                          size_t *count);
int rf_store_request(RFStore *store, const RFRequest *request);
int rf_store_request_state(RFStore *store, const char *id, const char *session, RFRequest *state);
int rf_store_requests_all(RFStore *store, RFRequest *rows, size_t limit,
                          size_t *count);
int rf_store_entry_meta(RFStore *store, RFModule module, const char *thread,
                        const char *id, int edited, int redacted,
                        const char *thread_root, const char *media_kind,
                        const char *media_name, int media_available,
                        const char *parts, const char *reply_to);
/* Missing source flags use explicit acknowledgements, never scroll position. */
enum { RF_UNREAD_LOCAL = -1 };
int rf_store_mess_target(RFStore *store, const char *thread, char event[RF_ID_SIZE]);
int rf_store_mess_marker(RFStore *store, const char *thread, const char *event);
int rf_store_mess_seen(RFStore *store, const char *thread, const char *event);
int rf_store_thread_meta(RFStore *store, RFModule module, const char *id,
                         const char *provider, const char *kind, int unread);
int rf_store_cursor_get(RFStore *store, RFModule module, char *out);
int rf_store_cursor_set(RFStore *store, RFModule module, const char *cursor);
void rf_operation_id(char operation[RF_OPERATION_SIZE],int64_t created);
int rf_store_send(RFStore *store, const RFSend *send);
int rf_store_send_goal(RFStore *store, const RFSend *send, const char *goal);
/* Guarded state transition. The allowed graph is the dispatch contract:
 * QUEUED/SENDING/UNKNOWN -> SENDING (dispatch attempt), SENDING -> UNKNOWN
 * (interrupted outcome), SENDING/UNKNOWN -> ACCEPTED/FAILED (receipt), and
 * FAILED -> UNKNOWN (explicit retry re-queues the SAME durable operation
 * for the worker's status lookup before any re-dispatch; the operationId
 * and payload are never rewritten). Anything else is SQLITE_MISUSE, and a
 * transition whose `previous` does not match the stored state is
 * SQLITE_NOTFOUND. */
int rf_store_send_state(RFStore *store, const char *operation,
                        RFSendState previous, RFSendState next);
/* Bounded outbox projection for one thread, for small list markers: the
 * most urgent unreconciled send state (FAILED > UNKNOWN > SENDING >
 * QUEUED) among rows created at or after the epoch bound `since`, or
 * *urgent = 0 when there are none. Index-local range read on the outbox
 * page index with LIMIT 1; accepted rows never surface a marker. */
int rf_store_thread_send_state(RFStore *store, RFModule module,
                               const char *thread, int64_t since,
                               int *urgent, RFSendState *state);
int rf_store_outbox_counts(RFStore *store, int *queued, int *unknown, int *failed);
int rf_store_mess_echo(RFStore *store,const char *thread,const char *operation,char echo[RF_ID_SIZE]);
int rf_store_outbox(RFStore *store, RFModule module, const char *thread,
                    RFSend *rows, size_t limit, size_t *count);
/* Reply inspector lookup: one committed entry by primary key
 * (module,thread,id). *found is set to 0 when the row is absent, e.g. a
 * reply target whose history page is not cached yet. */
int rf_store_entry_get(RFStore *store, RFModule module, const char *thread,
                       const char *id, int *found, RFEntry *out);

#endif
