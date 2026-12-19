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

int main(void)
{
  char path[] = "/tmp/refainery-store-test-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0);
  assert(close(fd) == 0);
  RFStore store;
  OK(rf_store_open(&store, path));
  test_windows(&store);
  test_cursor(&store);
  test_outbox(&store);
  rf_store_close(&store);
  OK(rf_store_open(&store, path));
  RFSend rows[2];
  size_t n;
  OK(rf_store_outbox(&store, RF_MESS, "b", rows, 2, &n));
  assert(n == 1 && rows[0].status == RF_UNKNOWN);
  rf_store_close(&store);
  assert(unlink(path) == 0);
  puts("store: counts, deep virtualized windows, rollback and restart passed");
  return 0;
}