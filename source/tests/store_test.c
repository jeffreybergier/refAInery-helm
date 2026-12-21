#include "parts.h"
#include "store.h"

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
  /* Deep windows walk the index directly: no table scan, no sort. */
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0);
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
  assert(plan.full == 0 && plan.sorts == 0 && plan.steps > 0);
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

int main(void)
{
  char path[] = "/tmp/refainery-store-test-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0);
  assert(close(fd) == 0);
  RFStore store;
  OK(rf_store_open(&store, path));
  test_windows(&store);
  test_sessions(&store);
  test_rich_meta(&store);
  test_reply_lookup(&store);
  test_reactions(&store);
  test_thread_replies(&store);
  test_cursor(&store);
  test_outbox(&store);
  test_service_filter(&store);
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
  long count = 0;
  OK(rf_store_thread_count_service(&store, RF_MESS, "matrix", &count));
  assert(count == 3);
  RFEntry kept[2];
  OK(rf_store_thread_reply_count(&store, RF_MESS, "b", "$keep", &count));
  assert(count == 2);
  OK(rf_store_thread_replies_at(&store, RF_MESS, "b", "$keep", 0, kept, 2, &n));
  assert(n == 2 && !strcmp(kept[0].id, "$k2") && !strcmp(kept[1].id, "$k1"));
  rf_store_close(&store);
  assert(unlink(path) == 0);
  puts("store: counts, deep virtualized windows, sessions, rich meta, reply "
       "lookup, reactions, thread replies, service filter, prefs, rollback "
       "and restart passed");
  return 0;
}