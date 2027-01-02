#include "parts.h"
#include "store.h"
#include "session_catalog.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define OK(call) assert((call) == SQLITE_OK)

typedef struct { int full, sorts, steps; } Plan;

static int measure_page(unsigned event, void *data, void *statement, void *elapsed)
{
  (void)elapsed;
  if (event != SQLITE_TRACE_PROFILE) return 0;
  Plan *plan = data;
  plan->full += sqlite3_stmt_status(statement, SQLITE_STMTSTATUS_FULLSCAN_STEP, 0);
  plan->sorts += sqlite3_stmt_status(statement, SQLITE_STMTSTATUS_SORT, 0);
  plan->steps += sqlite3_stmt_status(statement, SQLITE_STMTSTATUS_VM_STEP, 0);
  return 0;
}

static void test_windows(RFStore *store)
{
  RFThread rows[3];
  RFEntry entries[3];
  size_t n = 0;
  long count = 0;
  OK(rf_store_begin(store));
  OK(rf_store_thread(store, RF_MESS, "a", 3, "Alpha"));
  OK(rf_store_thread(store, RF_MESS, "b", 3, "Boiler room"));
  OK(rf_store_thread(store, RF_MESS, "c", 2, "Copper"));
  OK(rf_store_thread(store, RF_FLOOR, "a", 8, "Build kiln"));
  for (int i = 0; i < 10000; i++) {
    char key[32];
    (void)snprintf(key, sizeof key, "event-%05d", i);
    OK(rf_store_entry(store, RF_MESS, "b", key, i / 2, "Ada", "煤煙 🔧"));
  }
  OK(rf_store_cursor_set(store, RF_FLOOR, "epoch:3"));
  OK(rf_store_commit(store));
  OK(rf_store_thread_count(store, RF_MESS, &count));
  assert(count == 3);
  OK(rf_store_thread_count(store, RF_FLOOR, &count));
  assert(count == 1);
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(n == 2 && !strcmp(rows[0].id, "b") && !strcmp(rows[1].id, "a"));
  assert(!strcmp(rows[0].preview, "煤煙 🔧") && !rows[1].preview[0]);
  OK(rf_store_entry_meta(store, RF_MESS, "b", "event-09999", 0, 1, "", "", "", 0, "", ""));
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(!strcmp(rows[0].preview, "[Message redacted]"));
  OK(rf_store_thread_meta(store, RF_MESS, "b", "matrix", "group", RF_UNREAD_LOCAL));
  OK(rf_store_threads_at_service(store, RF_MESS, "matrix", 0, rows, 2, &n));
  assert(n == 1 && rows[0].unread);
  char target[RF_ID_SIZE];
  OK(rf_store_mess_target(store, "b", target));
  assert(!strcmp(target,"event-09999"));
  OK(rf_store_mess_seen(store, "b", target));
  OK(rf_store_mess_target(store, "b", target));
  assert(!*target);
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(!rows[0].unread);
  OK(rf_store_threads_at(store, RF_MESS, 2, rows, 2, &n));
  assert(n == 1 && !strcmp(rows[0].id, "c"));
  OK(rf_store_threads_at(store, RF_MESS, 3, rows, 2, &n));
  assert(n == 0);
  OK(rf_store_entry_count(store, RF_MESS, "b", &count));
  assert(count == 10000);
  OK(rf_store_entries_at(store, RF_MESS, "b", 0, entries, 2, &n));
  assert(n == 2 && !strcmp(entries[0].id, "event-09999"));
  assert(!strcmp(entries[1].id, "event-09998"));
  OK(rf_store_entry(store, RF_MESS, "b", "new", 6000, "Ada", "New"));
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(rows[0].unread);
  OK(rf_store_mess_seen(store, "b", "event-09999"));
  OK(rf_store_mess_target(store, "b", target));
  assert(!strcmp(target,"new"));
  OK(rf_store_owner(store, "b", NULL, "new", 1));
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(!rows[0].unread);
  OK(rf_store_owner(store, "b", NULL, "new", 0));
  OK(rf_store_thread_meta(store, RF_MESS, "b", "", "", 0));
  OK(rf_store_threads_at(store, RF_MESS, 0, rows, 2, &n));
  assert(!rows[0].unread);
  OK(rf_store_entries_at(store, RF_MESS, "b", 0, entries, 1, &n));
  assert(n == 1 && !strcmp(entries[0].id, "new"));
  OK(rf_store_entries_at(store, RF_MESS, "b", 10000, entries, 2, &n));
  assert(n == 1 && !strcmp(entries[0].id, "event-00000"));
  OK(rf_store_entries_at(store, RF_MESS, "b", 10001, entries, 2, &n));
  assert(n == 0);
  OK(rf_store_entries_at(store, RF_MESS, "a", 0, entries, 2, &n));
  assert(n == 0);
  assert(rf_store_entries_at(store, RF_MESS, "b", 0, entries, 0, &n) == SQLITE_RANGE);
  Plan plan = { 0, 0, 0 };
  OK(sqlite3_trace_v2(store->db, SQLITE_TRACE_PROFILE, measure_page, &plan));
  OK(rf_store_entries_at(store, RF_MESS, "b", 9998, entries, 2, &n));
  OK(sqlite3_trace_v2(store->db, 0, NULL, NULL));
  assert(n == 2 && !strcmp(entries[0].id, "event-00002"));
  assert(!strcmp(entries[1].id, "event-00001"));
  /* Seek through the covering index before probing document and entry
   * metadata. The budget leaves room for SQLite version differences. */
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0 && plan.steps < 60000);
}

static void test_cursor(RFStore *store)
{
  char cursor[RF_CURSOR_SIZE];
  OK(rf_store_cursor_get(store, RF_FLOOR, cursor));
  assert(!strcmp(cursor, "epoch:3"));
  OK(rf_store_begin(store));
  OK(rf_store_cursor_set(store, RF_FLOOR, "epoch:4"));
  OK(rf_store_thread(store, RF_FLOOR, "discard", 0, "Uncommitted"));
  OK(rf_store_rollback(store));
  OK(rf_store_cursor_get(store, RF_FLOOR, cursor));
  assert(!strcmp(cursor, "epoch:3"));
  RFThread rows[2];
  size_t n;
  OK(rf_store_threads_at(store, RF_FLOOR, 0, rows, 2, &n));
  assert(n == 1);
}

static void test_outbox(RFStore *store)
{
  RFSend first = { .module = RF_MESS, .created = 999, .operation = "op1",
                   .thread = "b", .text = "Ready 🔧" };
  OK(rf_store_send(store, &first));
  OK(rf_store_send(store, &first));
  (void)snprintf(first.text, sizeof first.text, "Different");
  assert(rf_store_send(store, &first) == SQLITE_CONSTRAINT);
  RFSend rows[2];
  size_t n;
  OK(rf_store_outbox(store, RF_MESS, "b", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_QUEUED);
  OK(rf_store_send_state(store, "op1", RF_QUEUED, RF_SENDING));
  assert(rf_store_send_state(store, "op1", RF_QUEUED, RF_SENDING) == SQLITE_NOTFOUND);
  OK(rf_store_send_state(store, "op1", RF_SENDING, RF_UNKNOWN));
  assert(rf_store_send_state(store, "op1", RF_UNKNOWN, RF_QUEUED) == SQLITE_MISUSE);
  OK(rf_store_outbox(store, RF_MESS, "b", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_UNKNOWN && !strcmp(rows[0].text, "Ready 🔧"));
  /* Retry contract: FAILED -> UNKNOWN is the only retry edge; it re-queues
   * the SAME persisted row (operation and body are never rewritten) so the
   * dispatcher runs the status lookup before any re-dispatch. A second
   * retry of an already re-queued row is NOTFOUND, never a duplicate. */
  OK(rf_store_send_state(store, "op1", RF_UNKNOWN, RF_FAILED));
  int queued,unknown,failed;
  OK(rf_store_outbox_counts(store,&queued,&unknown,&failed));
  assert(!queued && !unknown && failed==1);
  assert(rf_store_send_state(store, "op1", RF_FAILED, RF_QUEUED) == SQLITE_MISUSE);
  assert(rf_store_send_state(store, "op1", RF_FAILED, RF_SENDING) == SQLITE_MISUSE);
  assert(rf_store_send_state(store, "op1", RF_FAILED, RF_ACCEPTED) == SQLITE_MISUSE);
  OK(rf_store_send_state(store, "op1", RF_FAILED, RF_UNKNOWN));
  assert(rf_store_send_state(store, "op1", RF_FAILED, RF_UNKNOWN) == SQLITE_NOTFOUND);
  OK(rf_store_outbox(store, RF_MESS, "b", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_UNKNOWN && !strcmp(rows[0].operation, "op1") &&
         !strcmp(rows[0].text, "Ready 🔧"));
  /* Bounded list-marker projection on a separate thread: most urgent
   * unreconciled state wins; accepted-only threads carry no marker and
   * the window bound excludes older rows. */
  RFSend second = { .module = RF_MESS, .created = 1000, .operation = "op2",
                    .thread = "c", .text = "Other thread" };
  RFSend third = { .module = RF_MESS, .created = 999, .operation = "op3",
                   .thread = "d", .text = "Uncertain twin" };
  RFSend fourth = { .module = RF_MESS, .created = 1001, .operation = "op4",
                    .thread = "d", .text = "Failed twin" };
  OK(rf_store_send(store, &second));
  OK(rf_store_send(store, &third));
  OK(rf_store_send(store, &fourth));
  OK(rf_store_send_state(store, "op2", RF_QUEUED, RF_SENDING));
  OK(rf_store_outbox_counts(store,&queued,&unknown,&failed));
  assert(queued==3 && unknown==1 && !failed); /* sending + two queued */
  OK(rf_store_send_state(store, "op2", RF_SENDING, RF_ACCEPTED));
  OK(rf_store_outbox_counts(store,&queued,&unknown,&failed));
  assert(queued==2 && unknown==1 && !failed);
  OK(rf_store_send_state(store, "op3", RF_QUEUED, RF_SENDING));
  OK(rf_store_send_state(store, "op3", RF_SENDING, RF_UNKNOWN));
  OK(rf_store_send_state(store, "op4", RF_QUEUED, RF_SENDING));
  OK(rf_store_send_state(store, "op4", RF_SENDING, RF_FAILED));
  OK(rf_store_outbox_counts(store,&queued,&unknown,&failed));
  assert(!queued && unknown==2 && failed==1);
  int urgent = 1;
  RFSendState state = RF_QUEUED;
  OK(rf_store_thread_send_state(store, RF_MESS, "d", 0, &urgent, &state));
  assert(urgent && state == RF_FAILED); /* FAILED outranks the UNKNOWN row */
  OK(rf_store_thread_send_state(store, RF_MESS, "d", 1000, &urgent, &state));
  assert(urgent && state == RF_FAILED); /* the 999 row leaves the window */
  OK(rf_store_thread_send_state(store, RF_MESS, "d", 1002, &urgent, &state));
  assert(!urgent);
  OK(rf_store_thread_send_state(store, RF_MESS, "c", 0, &urgent, &state));
  assert(!urgent); /* accepted-only thread carries no marker */
  OK(rf_store_thread_send_state(store, RF_MESS, "nope", 0, &urgent, &state));
  assert(!urgent);
  assert(rf_store_thread_send_state(store, RF_MESS, "", 0, &urgent, &state) == SQLITE_RANGE);
}

/* Rich-send persistence: a standalone sticker queues with empty text, the wire
 * JSON array is stored beside it and reads back verbatim, and a blank send
 * (no text, no artwork) is still refused. */
static void test_outbox_artwork(RFStore *store)
{
  char flat[256], art[RF_ART_SIZE];
  RFArtworkOut ao;
  rf_artwork_init(&ao, flat, sizeof flat);
  assert(rf_artwork_add_sticker(&ao, "sticker-42", "sticker_heart") == 0);
  assert(rf_artwork_json(art, sizeof art, flat) == 0);
  assert(!strcmp(art, "[{\"pack\":\"sticker-42\",\"asset\":\"sticker_heart\"}]"));

  RFSend send = { .module = RF_MESS, .created = 1000, .operation = "art1",
                  .thread = "art", .text = "" };
  (void)snprintf(send.artwork, sizeof send.artwork, "%s", art);
  OK(rf_store_send(store, &send));
  /* Re-queueing the identical operation is an idempotent no-op. */
  OK(rf_store_send(store, &send));

  RFSend blank = { .module = RF_MESS, .created = 1001, .operation = "art2",
                   .thread = "art", .text = "" };   /* artwork stays empty */
  assert(rf_store_send(store, &blank) == SQLITE_RANGE);

  RFSend rows[2];
  size_t n;
  OK(rf_store_outbox(store, RF_MESS, "art", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_QUEUED);
  assert(!strcmp(rows[0].text, "") && !strcmp(rows[0].artwork, art));
}

static void test_sessions(RFStore *store)
{
  RFSession a = { 0 }, b = { 0 }, rows[4];
  size_t n = 0;
  (void)snprintf(a.key, sizeof a.key, "s1");
  (void)snprintf(a.title, sizeof a.title, "Kiln rebuild 🔧");
  a.modified = 9;
  a.unread = 1;
  (void)snprintf(a.cwd, sizeof a.cwd, "/var/kiln");
  (void)snprintf(a.goal, sizeof a.goal, "Rebuild the kiln");
  (void)snprintf(a.m_status, sizeof a.m_status, "running");
  (void)snprintf(a.m_kind, sizeof a.m_kind, "managed");
  (void)snprintf(a.m_run, sizeof a.m_run, "request-abc");
  (void)snprintf(a.m_agent, sizeof a.m_agent, "agent-001");
  a.is_root = 1;
  (void)snprintf(a.j_status, sizeof a.j_status, "running");
  (void)snprintf(a.d_first, sizeof a.d_first, "2026-12-20T00:00:00Z");
  OK(rf_store_session(store, &a));
  (void)snprintf(b.key, sizeof b.key, "s2");
  (void)snprintf(b.title, sizeof b.title, "Child check");
  b.modified = 8;
  (void)snprintf(b.m_run, sizeof b.m_run, "request-abc");
  b.depth = 1;
  OK(rf_store_session(store, &b));
  OK(rf_store_sessions_all(store, rows, 4, &n));
  assert(n == 2 && !strcmp(rows[0].key, "s1") && rows[0].unread == 1);
  assert(!strcmp(rows[0].title, "Kiln rebuild 🔧") && rows[0].is_root == 1);
  assert(!strcmp(rows[0].m_status, "running") && !strcmp(rows[1].m_run, "request-abc"));
  assert(rows[1].depth == 1 && !rows[1].unread);
  assert(rf_store_sessions_all(store, rows, 1, &n) == SQLITE_OK && n == 1);
  a.modified = 10;
  OK(rf_store_session(store, &a));
  OK(rf_store_sessions_all(store, rows, 4, &n));
  assert(n == 2 && rows[0].modified == 10);
  a.unread = 0;
  strcpy(a.answer,"New preview at the same timestamp");
  OK(rf_store_session(store,&a));
  OK(rf_store_sessions_all(store,rows,4,&n));
  assert(!rows[0].unread && !strcmp(rows[0].answer,a.answer));
  OK(rf_store_session_drop(store, "s2"));
  OK(rf_store_sessions_all(store, rows, 4, &n));
  assert(n == 1 && !strcmp(rows[0].key, "s1"));
  RFRequest r = { 0 };
  (void)snprintf(r.id, sizeof r.id, "request-abc");
  (void)snprintf(r.status, sizeof r.status, "running");
  (void)snprintf(r.received, sizeof r.received, "2026-12-20T00:00:00Z");
  (void)snprintf(r.run, sizeof r.run, "request-abc");
  (void)snprintf(r.goal, sizeof r.goal, "Rebuild the kiln");
  OK(rf_store_request(store, &r));
  RFRequest got[2];
  OK(rf_store_requests_all(store, got, 2, &n));
  assert(n == 1 && !strcmp(got[0].id, "request-abc") && !strcmp(got[0].goal, "Rebuild the kiln"));
  r.cancel = 1;
  OK(rf_store_request(store, &r));
  OK(rf_store_requests_all(store, got, 2, &n));
  assert(n == 1 && got[0].cancel == 1);
}

static void test_rich_meta(RFStore *store)
{
  RFEntry entries[2];
  RFThread threads[2];
  size_t n = 0;
  char flat[RF_TEXT_SIZE];
  RFPartsOut out;
  rf_parts_init(&out, flat, sizeof flat);
  OK(rf_parts_add_text(&out, "hello "));
  OK(rf_parts_add_emoji(&out, "x", 1));
  OK(rf_store_entry_meta(store, RF_MESS, "b", "new", 1, 0, "$root",
                         "image", "cat.png", 1, flat, "$reply"));
  OK(rf_store_entries_at(store, RF_MESS, "b", 0, entries, 2, &n));
  assert(n == 2 && entries[0].edited == 1 && entries[0].media_available == 1);
  assert(!strcmp(entries[0].thread_root, "$root") && !strcmp(entries[0].media_kind, "image"));
  assert(!strcmp(entries[0].media_name, "cat.png") && !entries[1].edited);
  assert(!strcmp(entries[0].parts, flat) && !strcmp(entries[0].reply_to, "$reply"));
  assert(entries[0].parts[0] && !entries[1].reply_to[0]);
  assert(!entries[1].media_kind[0] && !entries[1].thread_root[0]);
  OK(rf_store_thread_meta(store, RF_MESS, "b", "matrix", "group", 1));
  OK(rf_store_threads_at(store, RF_MESS, 0, threads, 2, &n));
  assert(n == 2 && threads[0].unread == 1);
  assert(!strcmp(threads[0].provider, "matrix") && !strcmp(threads[0].kind, "group"));
  assert(!threads[1].unread && !threads[1].provider[0]);

  /* The worker uses total_changes to decide whether to wake the UI. */
  int revision = sqlite3_total_changes(store->db);
  OK(rf_store_thread_meta(store, RF_MESS, "b", "matrix", "group", 1));
  assert(sqlite3_total_changes(store->db) == revision);
  OK(rf_store_entry_meta(store, RF_MESS, "b", "new", 1, 0, "$root",
                         "image", "cat.png", 1, flat, "$reply"));
  assert(sqlite3_total_changes(store->db) == revision);
  OK(rf_store_entry_meta(store, RF_MESS, "b", "new", 1, 0, "$root",
                         "image", "cat.png", 1, flat, "$new-reply"));
  assert(sqlite3_total_changes(store->db) == revision + 1);
  OK(rf_store_thread_meta(store, RF_MESS, "b", "matrix", "group", 0));
  assert(sqlite3_total_changes(store->db) == revision + 2);
  OK(rf_store_thread_meta(store, RF_MESS, "b", "matrix", "group", RF_UNREAD_LOCAL));
  OK(rf_store_mess_marker(store,"b","new"));
  char target[RF_ID_SIZE];
  OK(rf_store_mess_target(store,"b",target));
  assert(!*target);
}

/* Reply inspector: the root-message projection/lookup path. */
static void test_reply_lookup(RFStore *store)
{
  RFEntry row;
  int found = -1;
  OK(rf_store_begin(store));
  OK(rf_store_entry(store, RF_MESS, "b", "root-1", 5, "Ada",
                    "The quoted root 🔧"));
  OK(rf_store_entry_meta(store, RF_MESS, "b", "root-1", 0, 0, "", "", "", 0,
                         "", ""));
  OK(rf_store_entry(store, RF_MESS, "b", "reply-1", 6, "Sparks", "A reply"));
  OK(rf_store_entry_meta(store, RF_MESS, "b", "reply-1", 0, 0, "", "", "", 0,
                         "", "root-1"));
  OK(rf_store_commit(store));
  OK(rf_store_entry_get(store, RF_MESS, "b", "reply-1", &found, &row));
  assert(found && !strcmp(row.id, "reply-1") && row.key.time == 6);
  assert(!strcmp(row.author, "Sparks") && !strcmp(row.reply_to, "root-1"));
  OK(rf_store_entry_get(store, RF_MESS, "b", "root-1", &found, &row));
  assert(found && !strcmp(row.text, "The quoted root 🔧"));
  assert(!strcmp(row.author, "Ada") && !row.reply_to[0]);
  /* Absent target, other thread, and malformed ids all report cleanly. */
  OK(rf_store_entry_get(store, RF_MESS, "b", "missing", &found, &row));
  assert(!found);
  OK(rf_store_entry_get(store, RF_MESS, "a", "root-1", &found, &row));
  assert(!found);
  assert(rf_store_entry_get(store, RF_MESS, "b", "", &found, &row) == SQLITE_RANGE);
  assert(rf_store_entry_get(store, RF_MESS, "", "root-1", &found, &row) == SQLITE_RANGE);
  assert(rf_store_entry_get(store, RF_MESS, NULL, "root-1", &found, &row) == SQLITE_RANGE);
}

/* Reactions: per-message reaction projection with upsert, clear and rollback. */
static void test_reactions(RFStore *store)
{
  RFReaction rows[4];
  size_t n = 0;
  long count = 0;
  /* Stage reactions for one message inside a single transaction. */
  OK(rf_store_begin(store));
  OK(rf_store_reaction(store, RF_MESS, "b", "$msg", "$r1", "@alice:fixture.test", "\xf0\x9f\x91\x8d"));
  OK(rf_store_reaction(store, RF_MESS, "b", "$msg", "$r2", "@bob:fixture.test", "\xf0\x9f\x91\x8d"));
  OK(rf_store_reaction(store, RF_MESS, "b", "$msg", "$r3", "@carol:fixture.test", "\xe2\x9d\xa4"));
  OK(rf_store_commit(store));
  OK(rf_store_reaction_count(store, RF_MESS, "b", "$msg", &count));
  assert(count == 3);
  OK(rf_store_reactions_at(store, RF_MESS, "b", "$msg", rows, 4, &n));
  assert(n == 3);
  assert(!strcmp(rows[0].id, "$r1") && !strcmp(rows[0].sender, "@alice:fixture.test"));
  assert(!strcmp(rows[0].key, "\xf0\x9f\x91\x8d") && !strcmp(rows[2].id, "$r3"));
  /* Upsert: the same reaction id updated in place, not duplicated. */
  OK(rf_store_reaction(store, RF_MESS, "b", "$msg", "$r1", "@alice:fixture.test", "\xf0\x9f\x8e\x89"));
  OK(rf_store_reaction_count(store, RF_MESS, "b", "$msg", &count));
  assert(count == 3);
  OK(rf_store_reactions_at(store, RF_MESS, "b", "$msg", rows, 4, &n));
  assert(n == 3 && !strcmp(rows[0].key, "\xf0\x9f\x8e\x89"));
  /* Other messages and threads are untouched. */
  OK(rf_store_reaction_count(store, RF_MESS, "b", "$other", &count));
  assert(count == 0);
  OK(rf_store_reaction_count(store, RF_FLOOR, "b", "$msg", &count));
  assert(count == 0);
  /* A rollback drops uncommitted reactions. */
  OK(rf_store_begin(store));
  OK(rf_store_reaction(store, RF_MESS, "b", "$msg", "$r9", "@dave:fixture.test", "\xe2\x9c\xa8"));
  OK(rf_store_rollback(store));
  OK(rf_store_reaction_count(store, RF_MESS, "b", "$msg", &count));
  assert(count == 3);
  /* Clearing removes every reaction for that message only. */
  OK(rf_store_reactions_clear(store, RF_MESS, "b", "$msg"));
  OK(rf_store_reaction_count(store, RF_MESS, "b", "$msg", &count));
  assert(count == 0);
  OK(rf_store_reactions_at(store, RF_MESS, "b", "$msg", rows, 4, &n));
  assert(n == 0);
  /* Bad inputs are rejected before touching the database. */
  assert(rf_store_reaction(store, RF_MESS, "b", "$msg", "", "@x:f", "\xf0\x9f\x91\x8d") == SQLITE_RANGE);
  assert(rf_store_reactions_at(store, RF_MESS, "b", "$msg", rows, 0, &n) == SQLITE_RANGE);
}

/* Thread replies: per-root reply projection with upsert, clear, rollback,
 * bounded windows and a deep index-local window check. Leaves "$keep" staged
 * so the restart check below proves persistence. */
static void test_thread_replies(RFStore *store)
{
  RFEntry rows[4];
  size_t n = 0;
  long count = 0;
  /* Stage replies for one root inside a single transaction. */
  OK(rf_store_begin(store));
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r1", 510, "Ada",
                           "First reply"));
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r2", 520, "Sparks",
                           "Second reply"));
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r3", 515, "Ada",
                           "Middle reply"));
  OK(rf_store_commit(store));
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$root", &count));
  assert(count == 3);
  /* Newest first: time DESC with the id DESC tie breaker. */
  OK(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", 0, rows, 4, &n));
  assert(n == 3);
  assert(!strcmp(rows[0].id, "$r2") && rows[0].key.time == 520);
  assert(!strcmp(rows[0].author, "Sparks") && !strcmp(rows[0].text, "Second reply"));
  assert(!strcmp(rows[1].id, "$r3") && rows[1].key.time == 515);
  assert(!strcmp(rows[2].id, "$r1") && !strcmp(rows[2].text, "First reply"));
  /* Reply rows reuse RFEntry with the unused fields zeroed. */
  assert(!rows[0].parts[0] && !rows[0].reply_to[0] && !rows[0].thread_root[0]);
  assert(!rows[0].media_kind[0] && !rows[0].edited && !rows[0].redacted);
  /* Bounded windows: offset steps and past-the-end read cleanly. */
  OK(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", 2, rows, 4, &n));
  assert(n == 1 && !strcmp(rows[0].id, "$r1"));
  OK(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", 3, rows, 4, &n));
  assert(n == 0);
  assert(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", 0, rows, 0, &n) == SQLITE_RANGE);
  assert(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", -1, rows, 4, &n) == SQLITE_RANGE);
  /* Other roots, threads and modules are untouched. */
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$other", &count));
  assert(count == 0);
  OK(rf_store_thread_reply_count(store, RF_MESS, "a", "$root", &count));
  assert(count == 0);
  OK(rf_store_thread_reply_count(store, RF_FLOOR, "b", "$root", &count));
  assert(count == 0);
  /* Replies never leak into the conversation entries. */
  int found = -1;
  RFEntry row;
  OK(rf_store_entry_get(store, RF_MESS, "b", "$r1", &found, &row));
  assert(!found);
  /* Upsert: the same reply id updated in place, not duplicated. */
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r1", 511, "Ada",
                           "Edited reply"));
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$root", &count));
  assert(count == 3);
  OK(rf_store_thread_replies_at(store, RF_MESS, "b", "$root", 2, rows, 4, &n));
  assert(n == 1 && !strcmp(rows[0].text, "Edited reply") && rows[0].key.time == 511);
  /* A rollback drops uncommitted replies. */
  OK(rf_store_begin(store));
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r9", 600, "Dave",
                           "Lost reply"));
  OK(rf_store_rollback(store));
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$root", &count));
  assert(count == 3);
  /* A deep window over a large root stays index-local: no scan, no sort. */
  OK(rf_store_begin(store));
  for (int i = 0; i < 500; i++) {
    char id[24], body[32];
    (void)snprintf(id, sizeof id, "$deep-%04d", i);
    (void)snprintf(body, sizeof body, "Deep reply %04d", i);
    OK(rf_store_thread_reply(store, RF_MESS, "b", "$deep", id, 1000 + i,
                             "Ada", body));
  }
  OK(rf_store_commit(store));
  Plan plan = { 0, 0, 0 };
  OK(sqlite3_trace_v2(store->db, SQLITE_TRACE_PROFILE, measure_page, &plan));
  OK(rf_store_thread_replies_at(store, RF_MESS, "b", "$deep", 498, rows, 2, &n));
  OK(sqlite3_trace_v2(store->db, 0, NULL, NULL));
  assert(n == 2 && !strcmp(rows[0].id, "$deep-0001") &&
         !strcmp(rows[1].id, "$deep-0000"));
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0 && plan.steps < 3000);
  /* Clearing removes every reply for that root only. */
  OK(rf_store_thread_replies_clear(store, RF_MESS, "b", "$root"));
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$root", &count));
  assert(count == 0);
  OK(rf_store_thread_reply_count(store, RF_MESS, "b", "$deep", &count));
  assert(count == 500);
  /* Leave two replies staged for the restart persistence check. */
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$keep", "$k1", 7, "Ada", "Kept one"));
  OK(rf_store_thread_reply(store, RF_MESS, "b", "$keep", "$k2", 8, "Sparks", "Kept two"));
  /* Bad inputs are rejected before touching the database. */
  assert(rf_store_thread_reply(store, RF_MESS, "b", "$root", "", 1, "Ada", "x") == SQLITE_RANGE);
  assert(rf_store_thread_reply(store, RF_MESS, "b", "", "$r1", 1, "Ada", "x") == SQLITE_RANGE);
  assert(rf_store_thread_reply(store, RF_MESS, "b", "$root", "$r1", 1, "Ada", NULL) == SQLITE_RANGE);
  assert(rf_store_thread_replies_clear(store, RF_MESS, "b", "") == SQLITE_RANGE);
  assert(rf_store_thread_reply_count(store, RF_MESS, "b", NULL, &count) == SQLITE_RANGE);
}

/* LINE pack catalogs: staging, bounded OFFSET/LIMIT windows, per-room
 * isolation and the gated-import flag flip; independent of the service
 * filter, so it runs between the reactions and service-filter tests. */
static void test_packs(RFStore *store)
{
  RFPack packs[4];
  RFPackAsset assets[4];
  size_t n;
  long count;
  const char *room = "!helm:fixture.test";
  RFPack p1 = { .id = "sticker-42", .kind = "sticker", .name = "Hearts" };
  RFPack p2 = { .id = "emoji-abc123", .kind = "emoji", .name = "Animals", .imported = 1 };
  OK(rf_store_pack(store, room, &p1));
  OK(rf_store_pack(store, room, &p2));
  OK(rf_store_pack_count(store, room, &count));
  assert(count == 2);
  OK(rf_store_packs_at(store, room, 0, packs, 4, &n));
  assert(n == 2);
  /* Ordered by name then id: "Animals" precedes "Hearts". */
  assert(!strcmp(packs[0].id, "emoji-abc123") && packs[0].imported == 1);
  assert(!strcmp(packs[1].id, "sticker-42") && packs[1].imported == 0);
  /* Bounded window: limit and offset are honoured. */
  OK(rf_store_packs_at(store, room, 1, packs, 1, &n));
  assert(n == 1 && !strcmp(packs[0].id, "sticker-42"));
  assert(rf_store_packs_at(store, room, 0, packs, 0, &n) == SQLITE_RANGE);
  /* Idempotent upsert flips the imported flag in place, no duplicate row. */
  p1.imported = 1;
  OK(rf_store_pack(store, room, &p1));
  OK(rf_store_pack_count(store, room, &count));
  assert(count == 2);
  /* Each room owns a separate catalog. */
  OK(rf_store_pack_count(store, "!other:fixture.test", &count));
  assert(count == 0);
  OK(rf_store_packs_clear(store, room));
  OK(rf_store_pack_count(store, room, &count));
  assert(count == 0);
  /* Assets are staged and read per (room, pack). */
  RFPackAsset a1 = { .id = "sticker_heart", .name = "Heart" };
  RFPackAsset a2 = { .id = "sticker-star", .name = "Star" };
  OK(rf_store_pack_asset(store, room, "sticker-42", &a1));
  OK(rf_store_pack_asset(store, room, "sticker-42", &a2));
  OK(rf_store_pack_asset_count(store, room, "sticker-42", &count));
  assert(count == 2);
  OK(rf_store_pack_assets_at(store, room, "sticker-42", 0, assets, 4, &n));
  assert(n == 2 && !strcmp(assets[0].id, "sticker_heart"));
  assert(!strcmp(assets[1].id, "sticker-star"));
  OK(rf_store_pack_asset_count(store, room, "emoji-abc123", &count));
  assert(count == 0);
  /* Empty ids and empty rooms are rejected. */
  RFPack bad = { .id = "", .kind = "sticker", .name = "x" };
  assert(rf_store_pack(store, room, &bad) == SQLITE_RANGE);
  RFPackAsset bada = { .id = "", .name = "x" };
  assert(rf_store_pack_asset(store, room, "sticker-42", &bada) == SQLITE_RANGE);
  assert(rf_store_pack_count(store, "", &count) == SQLITE_RANGE);
  OK(rf_store_pack_assets_clear(store, room, "sticker-42"));
  OK(rf_store_pack_asset_count(store, room, "sticker-42", &count));
  assert(count == 0);
}


/* Service filter: provider-tagged threads, bounded per-provider windows and
 * the persisted preference. Runs after test_rich_meta, which leaves "b"
 * provider-tagged matrix; the reply/reaction/thread tests above add no
 * threads. */
static void test_service_filter(RFStore *store)
{
  RFThread rows[4];
  size_t n = 0;
  long count = 0;
  char pref[RF_SMALL_SIZE];
  /* Enough provider-tagged threads that the planner must walk the
   * provider index instead of scanning and sorting the whole list. */
  OK(rf_store_begin(store));
  for (int i = 0; i < 2000; i++) {
    char id[24], title[32];
    (void)snprintf(id, sizeof id, "svc-line-%04d", i);
    (void)snprintf(title, sizeof title, "Line %04d", i);
    OK(rf_store_thread(store, RF_MESS, id, 1000 + i, title));
    OK(rf_store_thread_meta(store, RF_MESS, id, "line", "chat", i % 7 == 0));
  }
  OK(rf_store_thread(store, RF_MESS, "svc-matrix-1", 5000, "Matrix one"));
  OK(rf_store_thread_meta(store, RF_MESS, "svc-matrix-1", "matrix", "group", 0));
  OK(rf_store_thread(store, RF_MESS, "svc-matrix-2", 5000, "Matrix two"));
  OK(rf_store_thread_meta(store, RF_MESS, "svc-matrix-2", "matrix", "conversation", 1));
  OK(rf_store_thread(store, RF_MESS, "svc-imessage-1", 5000, "iMessage one"));
  OK(rf_store_thread_meta(store, RF_MESS, "svc-imessage-1", "imessage", "chat", 0));
  OK(rf_store_commit(store));
  OK(rf_store_thread_count_service(store, RF_MESS, "line", &count));
  assert(count == 2000);
  /* "b" already carries provider matrix from test_rich_meta. */
  OK(rf_store_thread_count_service(store, RF_MESS, "matrix", &count));
  assert(count == 3);
  OK(rf_store_thread_count_service(store, RF_MESS, "imessage", &count));
  assert(count == 1);
  OK(rf_store_thread_count_service(store, RF_MESS, "sms", &count));
  assert(count == 0);
  OK(rf_store_thread_count_service(store, RF_FLOOR, "line", &count));
  assert(count == 0);
  /* Empty and NULL providers mean no filter. */
  OK(rf_store_thread_count_service(store, RF_MESS, NULL, &count));
  assert(count == 2006);
  OK(rf_store_thread_count_service(store, RF_MESS, "", &count));
  assert(count == 2006);
  /* Bounded windows per provider keep the time DESC, id DESC tie breakers. */
  OK(rf_store_threads_at_service(store, RF_MESS, "matrix", 0, rows, 2, &n));
  assert(n == 2 && !strcmp(rows[0].id, "svc-matrix-2") && rows[0].unread == 1);
  assert(!strcmp(rows[1].id, "svc-matrix-1") && !strcmp(rows[1].provider, "matrix"));
  OK(rf_store_threads_at_service(store, RF_MESS, "imessage", 0, rows, 2, &n));
  assert(n == 1 && !strcmp(rows[0].id, "svc-imessage-1"));
  OK(rf_store_threads_at_service(store, RF_MESS, "line", 0, rows, 2, &n));
  assert(n == 2 && !strcmp(rows[0].id, "svc-line-1999"));
  OK(rf_store_threads_at_service(store, RF_MESS, "line", 1999, rows, 2, &n));
  assert(n == 1 && !strcmp(rows[0].id, "svc-line-0000"));
  OK(rf_store_threads_at_service(store, RF_MESS, "line", 2000, rows, 2, &n));
  assert(n == 0);
  assert(rf_store_threads_at_service(store, RF_MESS, "line", 0, rows, 0, &n) == SQLITE_RANGE);
  assert(rf_store_threads_at_service(store, RF_MESS, "line", -1, rows, 2, &n) == SQLITE_RANGE);
  /* Unfiltered call through the service API matches the plain window. */
  OK(rf_store_threads_at_service(store, RF_MESS, NULL, 0, rows, 3, &n));
  assert(n == 3 && !strcmp(rows[0].id, "svc-matrix-2"));
  Plan plan = { 0, 0, 0 };
  OK(sqlite3_trace_v2(store->db, SQLITE_TRACE_PROFILE, measure_page, &plan));
  OK(rf_store_threads_at_service(store, RF_MESS, "line", 1998, rows, 2, &n));
  OK(sqlite3_trace_v2(store->db, 0, NULL, NULL));
  assert(n == 2 && !strcmp(rows[0].id, "svc-line-0001") &&
         !strcmp(rows[1].id, "svc-line-0000"));
  /* Deep filtered windows stay index-local: no table scan, no sort. */
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0);
  OK(rf_store_thread(store, RF_MESS, "svc-sms", 5001, "SMS one"));
  OK(rf_store_thread_meta(store, RF_MESS, "svc-sms", "sms", "chat", 0));
  OK(rf_store_thread_count_service(store, RF_MESS, "messages", &count));
  assert(count == 2);
  plan = (Plan){0, 0, 0};
  OK(sqlite3_trace_v2(store->db, SQLITE_TRACE_PROFILE, measure_page, &plan));
  OK(rf_store_threads_at_service(store, RF_MESS, "messages", 0, rows, 2, &n));
  OK(sqlite3_trace_v2(store->db, 0, NULL, NULL));
  assert(n == 2 && !strcmp(rows[0].id,"svc-sms") && !strcmp(rows[1].id,"svc-imessage-1"));
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0);
  RFChatCounts badges={0};
  OK(rf_store_chat_counts(store,&badges));
  assert(badges.line==286 && badges.messages==0 && badges.all>=287);
  int before=badges.all;
  OK(rf_store_thread_meta(store, RF_MESS, "svc-sms", "sms", "chat", 1));
  OK(rf_store_thread_meta(store, RF_MESS, "svc-imessage-1", "imessage", "chat", 1));
  OK(rf_store_chat_counts(store,&badges));
  assert(badges.messages==2 && badges.all==before+2);
  /* Preferences persist selections; missing keys read back empty. */
  OK(rf_store_pref_set(store, "mess.service", "line"));
  OK(rf_store_pref_get(store, "mess.service", pref, sizeof pref));
  assert(!strcmp(pref, "line"));
  OK(rf_store_pref_set(store, "mess.service", ""));
  OK(rf_store_pref_get(store, "mess.service", pref, sizeof pref));
  assert(!strcmp(pref, ""));
  OK(rf_store_pref_set(store, "mess.service", "matrix"));
  OK(rf_store_pref_get(store, "mess.service", pref, sizeof pref));
  assert(!strcmp(pref, "matrix"));
  OK(rf_store_pref_get(store, "mess.missing", pref, sizeof pref));
  assert(!strcmp(pref, ""));
  assert(rf_store_pref_set(store, "", "x") == SQLITE_RANGE);
  assert(rf_store_pref_get(store, "", pref, sizeof pref) == SQLITE_RANGE);
}

/* Per-chat drafts: local composer state keyed by (module,thread). Covers
 * set/get/clear, per-conversation isolation, the empty-thread new-goal
 * bucket, the RF_TEXT_SIZE bound and malformed inputs. Restart persistence
 * is verified in main() after the reopen, following the prefs pattern. */
static void test_drafts(RFStore *store)
{
  char text[RF_TEXT_SIZE];
  static char big[RF_TEXT_SIZE];
  /* A missing draft reads back empty. */
  OK(rf_store_draft_get(store, RF_MESS, "b", text, sizeof text));
  assert(!text[0]);
  /* Set, overwrite and read back, mixed script included. */
  OK(rf_store_draft_set(store, RF_MESS, "b", "Half-written reply \xf0\x9f\x94\xa7"));
  OK(rf_store_draft_get(store, RF_MESS, "b", text, sizeof text));
  assert(!strcmp(text, "Half-written reply \xf0\x9f\x94\xa7"));
  OK(rf_store_draft_set(store, RF_MESS, "b", "Revised draft"));
  OK(rf_store_draft_get(store, RF_MESS, "b", text, sizeof text));
  assert(!strcmp(text, "Revised draft"));
  /* Per-conversation isolation: other threads and modules stay untouched. */
  OK(rf_store_draft_set(store, RF_MESS, "a", "Other thread"));
  OK(rf_store_draft_set(store, RF_FLOOR, "b", "Other module"));
  OK(rf_store_draft_get(store, RF_MESS, "c", text, sizeof text));
  assert(!text[0]);
  OK(rf_store_draft_get(store, RF_FLOOR, "a", text, sizeof text));
  assert(!text[0]);
  /* The empty-thread composer (new goal) has its own bucket. */
  OK(rf_store_draft_set(store, RF_FLOOR, "", "New goal draft"));
  OK(rf_store_draft_get(store, RF_FLOOR, "", text, sizeof text));
  assert(!strcmp(text, "New goal draft"));
  /* Full-length drafts round-trip; one byte over the bound is rejected. */
  memset(big, 'x', RF_TEXT_SIZE - 1);
  OK(rf_store_draft_set(store, RF_MESS, "big", big));
  OK(rf_store_draft_get(store, RF_MESS, "big", text, sizeof text));
  assert(!strcmp(text, big) && strlen(text) == RF_TEXT_SIZE - 1);
  big[RF_TEXT_SIZE - 1] = 'y';
  assert(rf_store_draft_set(store, RF_MESS, "big", big) == SQLITE_RANGE);
  big[RF_TEXT_SIZE - 1] = '\0';
  /* Clear removes one conversation's draft only, and is idempotent. */
  OK(rf_store_draft_clear(store, RF_MESS, "b"));
  OK(rf_store_draft_get(store, RF_MESS, "b", text, sizeof text));
  assert(!text[0]);
  OK(rf_store_draft_get(store, RF_MESS, "a", text, sizeof text));
  assert(!strcmp(text, "Other thread"));
  OK(rf_store_draft_clear(store, RF_MESS, "b"));
  /* Malformed inputs are rejected before touching the database. */
  assert(rf_store_draft_set(store, RF_MESS, NULL, "x") == SQLITE_RANGE);
  assert(rf_store_draft_set(store, RF_MESS, "b", NULL) == SQLITE_RANGE);
  assert(rf_store_draft_get(store, RF_MESS, NULL, text, sizeof text) == SQLITE_RANGE);
  assert(rf_store_draft_get(store, RF_MESS, "b", text, 0) == SQLITE_RANGE);
  assert(rf_store_draft_clear(store, RF_MESS, NULL) == SQLITE_RANGE);
}

/* Raw WAL statements exercise the same persistent triggers as the worker,
 * and verify that version reads never bless an uncommitted UI projection. */
static void test_floor_version(const char *path,RFStore *ui)
{
  sqlite3 *writer=NULL;
  OK(sqlite3_open_v2(path,&writer,SQLITE_OPEN_READWRITE,NULL));
  OK(sqlite3_exec(writer,"CREATE TABLE synthetic_rec(stamp INTEGER); INSERT INTO synthetic_rec VALUES(0)",NULL,NULL,NULL));
  RFStoreVersion original=rf_store_floor_version(ui),global=rf_store_version(ui);
  OK(sqlite3_exec(writer,"BEGIN; UPDATE synthetic_rec SET stamp=1;"
    "INSERT INTO entries(module,thread,id,time,author,body) VALUES(1,'stamp-room','stamp-event',0,'','');"
    "INSERT INTO entry_meta(module,thread,id,redacted) VALUES(1,'stamp-room','stamp-event',1);"
    "INSERT INTO noc_targets VALUES(1,'stamp-room','','',1);"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('stamp-mess',1,'stamp-room','',1,0); COMMIT",
    NULL,NULL,NULL));
  assert(!rf_store_same_version(global,rf_store_version(ui)));
  OK(rf_store_reading(ui,RF_FLOOR,"stamp-room",&(RFReading){.id="stamp-event",.inset=1},1));
  OK(rf_store_draft_set(ui,RF_FLOOR,"stamp-room","not in the transcript"));
  assert(rf_store_same_version(original,rf_store_floor_version(ui)));

  OK(sqlite3_exec(writer,"BEGIN; UPDATE entries SET module=2 WHERE thread='stamp-room'",NULL,NULL,NULL));
  assert(rf_store_same_version(original,rf_store_floor_version(ui)));
  OK(sqlite3_exec(writer,"ROLLBACK",NULL,NULL,NULL));
  assert(rf_store_same_version(original,rf_store_floor_version(ui)));
  OK(rf_store_begin(ui));
  OK(rf_store_entry(ui,RF_FLOOR,"stamp-room","local-rollback",0,"","temporary"));
  assert(!rf_store_same_version(original,rf_store_floor_version(ui)));
  OK(rf_store_rollback(ui));
  assert(rf_store_same_version(original,rf_store_floor_version(ui)));

  const char *changes[]={
    "UPDATE entries SET module=2 WHERE thread='stamp-room'",
    "UPDATE entries SET body='updated' WHERE module=2 AND thread='stamp-room'",
    "UPDATE entry_meta SET module=2 WHERE thread='stamp-room'",
    "UPDATE entry_meta SET redacted=0 WHERE module=2 AND thread='stamp-room'",
    "INSERT INTO documents VALUES(2,'stamp-room','stamp-event','',0,'rf-md-1','desc:2',1,'',0,'old','[]','','')",
    "UPDATE documents SET markdown='new' WHERE owner='stamp-room'",
    "INSERT INTO noc_transcripts VALUES('stamp-room','',0,2)",
    "UPDATE noc_transcripts SET tier=1 WHERE id='stamp-room'",
    "UPDATE noc_targets SET module=2 WHERE id='stamp-room'",
    "UPDATE noc_targets SET enabled=0 WHERE id='stamp-room'",
    "INSERT INTO sessions(key,title,modified) VALUES('stamp-room','',0)",
    "UPDATE sessions SET m_run='regrouped' WHERE key='stamp-room'",
    "INSERT INTO requests(id,status) VALUES('stamp-request','running')",
    "UPDATE requests SET status='failed' WHERE id='stamp-request'",
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('stamp-send',2,'stamp-room','',1,0)",
    "INSERT OR REPLACE INTO outbox(operation,module,thread,body,created,state) VALUES('stamp-send',1,'stamp-room','',1,0)",
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('stamp-send-2',2,'stamp-room','',1,0)",
    "UPDATE OR REPLACE outbox SET operation='stamp-send-2' WHERE operation='stamp-send'",
    "DELETE FROM sessions WHERE key='stamp-room'",
    "DELETE FROM requests WHERE id='stamp-request'",
    "DELETE FROM noc_targets WHERE id='stamp-room'",
    "DELETE FROM noc_transcripts WHERE id='stamp-room'",
    "DELETE FROM documents WHERE owner='stamp-room'",
    "DELETE FROM entry_meta WHERE thread='stamp-room'",
    "UPDATE entries SET module=1 WHERE thread='stamp-room' AND module=2",
    "INSERT INTO entries(module,thread,id,time,author,body) VALUES(2,'stamp-room','delete',0,'','')",
    "DELETE FROM entries WHERE module=2 AND thread='stamp-room'"
  };
  for (size_t i=0;i<sizeof changes/sizeof *changes;i++) {
    RFStoreVersion before=rf_store_floor_version(ui);
    OK(sqlite3_exec(writer,changes[i],NULL,NULL,NULL));
    assert(!rf_store_same_version(before,rf_store_floor_version(ui)));
  }
  OK(sqlite3_exec(writer,"INSERT INTO noc_transcripts VALUES('stamp-room','',0,2)",NULL,NULL,NULL));
  RFStoreVersion quiet=rf_store_floor_version(ui);
  OK(sqlite3_exec(writer,"UPDATE outbox SET state=1 WHERE operation='stamp-send-2';"
    "DELETE FROM outbox WHERE operation='stamp-mess';"
    "UPDATE noc_transcripts SET cursor='progress',older=1 WHERE id='stamp-room'",NULL,NULL,NULL));
  assert(rf_store_same_version(quiet,rf_store_floor_version(ui)));
  OK(rf_store_entry(ui,RF_FLOOR,"stamp-room","local-commit",0,"","committed"));
  RFStoreVersion committed=rf_store_floor_version(ui);
  assert(!rf_store_same_version(quiet,committed));
  OK(rf_store_entry_meta(ui,RF_FLOOR,"stamp-room","local-commit",0,1,"","","",0,"",""));
  assert(!rf_store_same_version(committed,rf_store_floor_version(ui)));
  /* A raw writer can REPLACE by rowid, with SQLite's implicit DELETE
   * triggers disabled. The replacement MESS row itself is out of scope. */
  OK(sqlite3_exec(writer,"PRAGMA recursive_triggers=OFF;"
    "INSERT INTO entries(rowid,module,thread,id,time,author,body) VALUES(-101,2,'stamp-room','victim',0,'','');"
    "INSERT INTO documents(rowid,module,owner,id,box,slot,profile,ref,state,revision,bytes,markdown,assets,title,subtitle)"
    " VALUES(-102,2,'stamp-room','victim','',0,'rf-md-1','desc:2',1,'',0,'old','[]','','');"
    "INSERT INTO noc_targets(rowid,module,id,enabled) VALUES(-103,2,'victim',1);"
    "INSERT INTO noc_targets(rowid,module,id,enabled) VALUES(-104,1,'unrelated',1);"
    "INSERT INTO thread_replies(module,thread,root,id,time,author,body) VALUES(2,'stamp-room','root','reply',0,'','');"
    "INSERT INTO outbox(operation,module,thread,body,created,state) VALUES('stamp-delete',2,'stamp-room','',1,0);"
    "INSERT INTO threads(module,id,time,title) VALUES(2,'stamp-delete',0,'');",NULL,NULL,NULL));
  const char *removals[]={
    "INSERT OR REPLACE INTO entries(rowid,module,thread,id,time,author,body) VALUES(-101,1,'other','other',0,'','')",
    ("REPLACE INTO documents(rowid,module,owner,id,box,slot,profile,ref,state,revision,bytes,markdown,assets,title,subtitle)"
     " VALUES(-102,3,'other','other','',0,'rf-md-1','other',1,'',0,'','[]','','')"),
    "UPDATE OR REPLACE noc_targets SET rowid=-103 WHERE rowid=-104",
    "DELETE FROM thread_replies WHERE module=2 AND thread='stamp-room'",
    "DELETE FROM outbox WHERE operation='stamp-delete'",
    "DELETE FROM threads WHERE module=2 AND id='stamp-delete'"
  };
  for (size_t i=0;i<sizeof removals/sizeof *removals;i++) {
    RFStoreVersion before=rf_store_floor_version(ui);
    OK(sqlite3_exec(writer,removals[i],NULL,NULL,NULL));
    if (rf_store_same_version(before,rf_store_floor_version(ui))) fprintf(stderr,"Missing FLOOR change: %s\n",removals[i]);
    assert(!rf_store_same_version(before,rf_store_floor_version(ui)));
  }
  OK(sqlite3_close(writer));
}

static void test_floor_migration(void)
{
  char path[]="/tmp/refainery-floor-migration-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && close(fd)==0);
  sqlite3 *raw=NULL;
  OK(sqlite3_open(path,&raw));
  OK(sqlite3_exec(raw,"CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,cursor TEXT NOT NULL,older INTEGER NOT NULL);"
    "INSERT INTO noc_transcripts VALUES('old','continuation',61);"
    "CREATE TABLE noc_targets(module INTEGER,id TEXT,provider TEXT,account TEXT,enabled INTEGER,PRIMARY KEY(module,id));"
    "INSERT INTO noc_targets VALUES(2,'old','','',1);"
    /* Reject publishing the repaired stamp after DDL has run. */
    "CREATE TABLE floor_generation(singleton INTEGER PRIMARY KEY,generation INTEGER CHECK(generation=0));"
    "INSERT INTO floor_generation VALUES(1,0);",NULL,NULL,NULL));
  RFStore ui, second;
  assert(rf_store_open(&ui,path)!=SQLITE_OK && !ui.db);
  sqlite3_stmt *q=NULL;
  OK(sqlite3_prepare_v2(raw,"SELECT name FROM sqlite_master WHERE type='trigger' AND name LIKE 'floor_change_%'",-1,&q,NULL));
  assert(sqlite3_step(q)==SQLITE_DONE);
  OK(sqlite3_finalize(q));
  assert(sqlite3_prepare_v2(raw,"SELECT tier FROM noc_transcripts",-1,&q,NULL)!=SQLITE_OK);
  OK(sqlite3_exec(raw,"DROP TABLE floor_generation",NULL,NULL,NULL));
  OK(rf_store_open(&ui,path));
  OK(sqlite3_prepare_v2(raw,"SELECT cursor,older,tier,enabled FROM noc_transcripts JOIN noc_targets USING(id) WHERE id='old'",-1,&q,NULL));
  assert(sqlite3_step(q)==SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(q,0),"continuation") &&
    sqlite3_column_int(q,1)==61 && sqlite3_column_int(q,2)==1 && sqlite3_column_int(q,3)==1);
  OK(sqlite3_finalize(q));

  RFStoreVersion before=rf_store_floor_version(&ui);
  OK(sqlite3_exec(raw,"DROP TRIGGER floor_change_noc_transcripts_u; DROP TRIGGER floor_change_noc_targets_d;"
    "UPDATE noc_transcripts SET tier=4 WHERE id='old'",NULL,NULL,NULL));
  assert(rf_store_same_version(before,rf_store_floor_version(&ui)));
  OK(rf_store_open(&second,path));
  rf_store_close(&second);
  RFStoreVersion repaired=rf_store_floor_version(&ui);
  assert(!rf_store_same_version(before,repaired));
  OK(rf_store_open(&second,path));
  rf_store_close(&second);
  assert(rf_store_same_version(repaired,rf_store_floor_version(&ui)));
  OK(sqlite3_exec(raw,"SAVEPOINT page; DELETE FROM noc_targets WHERE id='old';"
    "ROLLBACK TO page; RELEASE page;",NULL,NULL,NULL));
  assert(rf_store_same_version(repaired,rf_store_floor_version(&ui)));
  OK(sqlite3_exec(raw,"SAVEPOINT page; DELETE FROM noc_targets WHERE id='old'; RELEASE page;",NULL,NULL,NULL));
  RFStoreVersion deleted=rf_store_floor_version(&ui);
  assert(!rf_store_same_version(repaired,deleted));
  OK(sqlite3_exec(raw,"UPDATE noc_transcripts SET tier=1 WHERE id='old'",NULL,NULL,NULL));
  assert(!rf_store_same_version(deleted,rf_store_floor_version(&ui)));
  rf_store_close(&ui);
  OK(sqlite3_close(raw));
  assert(unlink(path)==0);
}

// @relation(RF-SWT-HELM-012, RF-SWT-HELM-013, scope=range_start, role=Test)
static void test_floor_stream(void)
{
  char path[]="/tmp/refainery-floor-test-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && close(fd)==0);
  RFStore db={0};
  OK(rf_store_open(&db,path));
  OK(sqlite3_exec(db.db,"BEGIN; WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<89) "
    "INSERT INTO sessions(key,title,modified,m_request,m_run,is_root,m_agent,m_parent) "
    "SELECT printf('s%03d',i),'Shared Name',1,'job','run',i=1,printf('agent-%03d',i),"
    "CASE i WHEN 1 THEN '' WHEN 89 THEN 's002' ELSE 's001' END FROM n;"
    "INSERT INTO floor_view SELECT key,0,0,0,0,0 FROM sessions;"
    "INSERT INTO floor_lines SELECT m_parent,9,rowid,title,'',1,0,key FROM sessions WHERE NOT is_root;"
    "INSERT INTO noc_transcripts SELECT key,'head',0,1 FROM sessions;"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,key,'assignment',1,'User','Delegated prompt','goal',1 FROM sessions WHERE NOT is_root;"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms,agent_ref) "
    "SELECT 2,m_parent,'receipt/'||key,100000+rowid,'Delivered','Receipt','report',50000,m_agent FROM sessions WHERE NOT is_root;"
    "COMMIT",NULL,NULL,NULL));
  RFFloorTimeline t={0};
  RFEntry *window=calloc(RF_PAGE_MAX,sizeof *window);
  assert(window);
  /* Branch traversal must seek the children of each visited parent rather
   * than scanning all same-run siblings for each parent. */
  Plan branch={0};
  OK(sqlite3_trace_v2(db.db,SQLITE_TRACE_PROFILE,measure_page,&branch));
  assert(rf_group_contains(&db,"s001","s089"));
  OK(sqlite3_trace_v2(db.db,0,NULL,NULL));
  fprintf(stderr,"FLOOR branch traversal: %d VM steps\n",branch.steps);
  assert(branch.steps>0 && branch.steps<20000);
  /* An implicit-root child still needs a projected edge; a different run
   * must not become reachable just because its parent key matches. */
  OK(sqlite3_exec(db.db,"SAVEPOINT parents; UPDATE sessions SET m_parent='' WHERE key='s002'",NULL,NULL,NULL));
  assert(rf_group_contains(&db,"s001","s089"));
  OK(sqlite3_exec(db.db,"UPDATE sessions SET m_run='other' WHERE key='s002'",NULL,NULL,NULL));
  assert(!rf_group_contains(&db,"s001","s089"));
  OK(sqlite3_exec(db.db,"ROLLBACK TO parents; RELEASE parents",NULL,NULL,NULL));
  const int sizes[]={0,178,609,19704,24933};
  for (int tier=1;tier<=4;tier++) {
    char *setup=sqlite3_mprintf("BEGIN; UPDATE noc_transcripts SET tier=%d;"
      "WITH RECURSIVE n(i) AS (VALUES(%d) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
      "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
      "SELECT 2,printf('s%%03d',CASE WHEN i<=89 THEN 1 ELSE (i-1)%%89+1 END),printf('e%%05d',i),i,'Fixture','Same text',"
      "CASE WHEN i=1 THEN 'goal' WHEN i<=89 THEN 'spawn' WHEN i<=178 THEN 'report' WHEN i<=609 THEN 'answer' "
      "WHEN i<=19704 THEN 'call' ELSE 'thinking' END,1000+(i-1)/2 FROM n; COMMIT",tier,sizes[tier-1]+1,sizes[tier]);
    OK(sqlite3_exec(db.db,setup,NULL,NULL,NULL)); sqlite3_free(setup);
    /* All Agents includes each child's own goal and report. Only Chat
     * and above add the 88 pairs of parent-side navigation cards. */
    int events=sizes[tier]+(tier==1 ? 0 : 176);
    if (tier==1) {
      OK(rf_group_index(&db,"s001",tier,0,0,&t));
      assert(t.count==2); /* Root goal and own report, even with stale Chat rows. */
      /* Grouping must not inspect unrelated transcripts. */
      OK(sqlite3_exec(db.db,"SAVEPOINT other; WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<20000) "
        "INSERT INTO entries(module,thread,id,time,author,body,card) SELECT 2,'other',i,i,'','','report' FROM n",NULL,NULL,NULL));
      Plan reports={0};
      OK(sqlite3_trace_v2(db.db,SQLITE_TRACE_PROFILE,measure_page,&reports));
      OK(rf_group_index(&db,"s001",tier,1,0,&t));
      OK(sqlite3_trace_v2(db.db,0,NULL,NULL));
      assert(t.count==events);
      fprintf(stderr,"FLOOR receipt matching: %d VM steps\n",reports.steps);
      assert(reports.steps>0 && reports.steps<100000);
      OK(sqlite3_exec(db.db,"ROLLBACK TO other; RELEASE other",NULL,NULL,NULL));
    }
    for (int newest=0;newest<=1;newest++) {
      OK(rf_group_index(&db,"s001",tier,1,newest,&t));
      assert(t.count==events && !t.pending);
      int sum=0;
      for (int i=0;i<RF_TIME_BINS;i++) sum+=t.bins[i];
      assert(sum==events);
      assert(t.keys[rf_group_seek(&t,0)].stamp==1);
      assert(t.keys[rf_group_seek(&t,99999999)].stamp==t.end);
      int last=0;
      for (long offset=0;offset<t.count;offset+=RF_PAGE_MAX) {
        size_t got=0;
        OK(rf_group_window(&db,&t,"s001",offset,window,RF_PAGE_MAX,&got));
        assert(got>0);
        for (size_t j=0;j<got;j++) {
          const RFEntry *e=window+j;
          int index=(int)(newest ? offset+(long)j : t.count-1-offset-(long)j);
          if (index<88) {
            assert(e->occurred_ms==1 && !strcmp(e->author,"Assignment"));
            continue;
          }
          index-=88;
          if (tier==1) {
            assert(!*e->delegate && (!strcmp(e->card,"report") || !strcmp(e->card,"goal")));
            continue;
          }
          if (index>=sizes[tier]) {
            assert(e->occurred_ms==50000 && *e->delegate && *e->delegate_key);
            continue;
          }
          assert(e->occurred_ms==1000+index/2);
          /* Within a tie, order by stable member key, not insertion or prose. */
          int line=(int)e->key.time;
          assert((line-1)/2==index/2 && last!=line);
          last=line;
        }
      }
    }
  }
  /* Catalog presence probes should bring the actual timeline heads into
   * cache, not read a second, unrelated history index before opening. */
  OK(sqlite3_db_release_memory(db.db));
  RFSessionCatalog catalog;
  OK(rf_store_session_catalog(&db,0,1,&catalog));
  assert(catalog.ns==89);
  for (size_t i=0;i<catalog.ns;i++) assert(catalog.sessions[i].has_entries);
  rf_store_session_catalog_clear(&catalog);
  int misses,high;
  OK(sqlite3_db_status(db.db,SQLITE_DBSTATUS_CACHE_MISS,&misses,&high,1));
  OK(sqlite3_exec(db.db,"SELECT (SELECT rowid FROM entries INDEXED BY floor_event_time "
    "WHERE module=2 AND thread=sessions.key LIMIT 1) FROM sessions ORDER BY modified DESC,key",NULL,NULL,NULL));
  OK(sqlite3_db_status(db.db,SQLITE_DBSTATUS_CACHE_MISS,&misses,&high,0));
  fprintf(stderr,"FLOOR timeline head misses after catalog: %d\n",misses);
  assert(misses<10);
  /* Opening Agents must not pay for the other 89 history leaves either. */
  RFSession *roster=NULL;
  size_t members=0;
  OK(sqlite3_db_status(db.db,SQLITE_DBSTATUS_CACHE_MISS,&misses,&high,1));
  OK(rf_store_roster(&db,"s001",&roster,&members));
  assert(members==89);
  for (size_t i=0;i<members;i++) assert(roster[i].has_entries);
  free(roster);
  OK(sqlite3_db_status(db.db,SQLITE_DBSTATUS_CACHE_MISS,&misses,&high,0));
  fprintf(stderr,"FLOOR roster misses after catalog: %d\n",misses);
  assert(misses<20);
  /* A real second user message is not the delegated assignment. Error
   * and usage overrides already admitted by the server must survive too. */
  OK(sqlite3_exec(db.db,"UPDATE noc_transcripts SET tier=2 WHERE id IN ('s001','s002');"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) VALUES"
    "(2,'s002','followup',90001,'Operator','Update','prompt',51000),"
    "(2,'s002','error',90002,'Tool','Failed','error',52000),"
    "(2,'s002','usage',90003,'Usage','Metrics','usage',53000)",NULL,NULL,NULL));
  OK(rf_group_index(&db,"s001",2,1,0,&t));
  assert(t.pending==87 && rf_group_position(&db,&t,"s001","s002/assignment")>=0);
  assert(rf_group_position(&db,&t,"s001","s002/followup")>=0);
  assert(rf_group_position(&db,&t,"s001","s002/error")>=0);
  assert(rf_group_position(&db,&t,"s001","s002/usage")>=0);
  /* Do not mix cached children from a different filter projection. */
  OK(sqlite3_exec(db.db,"UPDATE floor_view SET hide_errors=1,usage=1 WHERE id='s001'",NULL,NULL,NULL));
  OK(rf_group_index(&db,"s001",2,1,0,&t));
  assert(t.pending==88 && rf_group_position(&db,&t,"s001","s002/followup")==-1);
  OK(sqlite3_exec(db.db,"UPDATE floor_view SET hide_errors=1,usage=1 WHERE id='s002'",NULL,NULL,NULL));
  OK(rf_group_index(&db,"s001",2,1,0,&t));
  assert(t.pending==87 && rf_group_position(&db,&t,"s001","s002/followup")>=0);
  RFStoreVersion before=rf_store_floor_version(&db);
  OK(sqlite3_exec(db.db,"DELETE FROM floor_lines WHERE target='s002'",NULL,NULL,NULL));
  assert(!rf_store_same_version(before,rf_store_floor_version(&db)));
  assert(!rf_group_contains(&db,"s001","s089"));
  OK(rf_group_index(&db,"s001",4,1,0,&t));
  assert(rf_group_position(&db,&t,"s001","s089/e00178")==-1);
  free(t.keys); free(window);
  rf_store_close(&db);
  assert(unlink(path)==0);
}
// @relation(RF-SWT-HELM-012, RF-SWT-HELM-013, scope=range_end)

int main(void)
{
  test_floor_stream();
  char path[] = "/tmp/refainery-store-test-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0);
  assert(close(fd) == 0);
  RFStore store;
  OK(rf_store_open(&store, path));
  test_windows(&store);
  {
    RFEntry e={.id="$item"}; RFChatFlag flag;
    OK(rf_store_thread(&store,RF_MESS,"!receipts",0,"Example"));
    OK(rf_store_mess_seen(&store,"!receipts","$item"));
    OK(sqlite3_exec(store.db,"INSERT INTO chat_flags VALUES(1,'!receipts','$item','main','@a','Alex',1),"
      "(1,'!receipts','$item','main','@b','Alex',1),(1,'!receipts','$item','$root','@c','Ken',1)",NULL,NULL,NULL));
    rf_chat_flags(&store,RF_MESS,"!receipts","",&e,1,&flag);
    assert(flag.seen && flag.count==2 && strcmp(flag.names[0],flag.names[1]));
    rf_chat_flags(&store,RF_MESS,"!receipts","$root",&e,1,&flag);
    assert(flag.count==1 && !strcmp(flag.names[0],"Ken"));
    e.redacted=1;
    rf_chat_flags(&store,RF_MESS,"!receipts","",&e,1,&flag);
    assert(!flag.seen && !flag.count);
    OK(sqlite3_exec(store.db,"DELETE FROM threads WHERE id='!receipts'",NULL,NULL,NULL));
  }
  test_sessions(&store);
  test_rich_meta(&store);
  test_reply_lookup(&store);
  test_reactions(&store);
  test_thread_replies(&store);
  test_packs(&store);
  test_cursor(&store);
  test_outbox(&store);
  test_outbox_artwork(&store);
  test_service_filter(&store);
  test_drafts(&store);
  rf_store_close(&store);
  OK(rf_store_open(&store, path));
  RFSend rows[2];
  size_t n;
  OK(rf_store_outbox(&store, RF_MESS, "b", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_UNKNOWN);
  RFSession survived[2];
  OK(rf_store_sessions_all(&store, survived, 2, &n));
  assert(n == 1 && !strcmp(survived[0].key, "s1"));
  char service[RF_SMALL_SIZE];
  OK(rf_store_pref_get(&store, "mess.service", service, sizeof service));
  assert(!strcmp(service, "matrix"));
  /* Drafts survive the restart exactly as committed; cleared drafts stay
   * cleared and the empty-thread bucket persists too. */
  char draft[RF_TEXT_SIZE];
  OK(rf_store_draft_get(&store, RF_MESS, "a", draft, sizeof draft));
  assert(!strcmp(draft, "Other thread"));
  OK(rf_store_draft_get(&store, RF_FLOOR, "", draft, sizeof draft));
  assert(!strcmp(draft, "New goal draft"));
  OK(rf_store_draft_get(&store, RF_MESS, "b", draft, sizeof draft));
  assert(!draft[0]);
  OK(rf_store_draft_get(&store, RF_MESS, "big", draft, sizeof draft));
  assert(strlen(draft) == RF_TEXT_SIZE - 1);
  long count = 0;
  OK(rf_store_thread_count_service(&store, RF_MESS, "matrix", &count));
  assert(count == 3);
  RFEntry kept[2];
  OK(rf_store_thread_reply_count(&store, RF_MESS, "b", "$keep", &count));
  assert(count == 2);
  OK(rf_store_thread_replies_at(&store, RF_MESS, "b", "$keep", 0, kept, 2, &n));
  assert(n == 2 && !strcmp(kept[0].id, "$k2") && !strcmp(kept[1].id, "$k1"));
  test_floor_migration();
  test_floor_version(path,&store);
  rf_store_close(&store);
  assert(unlink(path) == 0);
  puts("store: counts, deep virtualized windows, sessions, rich meta, reply "
       "lookup, reactions, thread replies, packs, drafts, service filter, "
       "prefs, rollback and restart passed");
  return 0;
}