#include "noc_outbox.h"
#include "parts.h"
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

static struct { char text[128]; int emoji_avail; } parts_seen;

static int collect_text(const RFPart *part, void *ctx)
{
  (void)ctx;
  if (part->kind == 't' &&
      strlen(parts_seen.text) + part->len < sizeof parts_seen.text)
    memcpy(parts_seen.text + strlen(parts_seen.text), part->data, part->len);
  if (part->kind == 'e' && part->avail) parts_seen.emoji_avail = 1;
  return 0;
}

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "check failed: %s\n", #test); return 1; } } while (0)

int main(int argc, char **argv)
{
  if (argc != 5) return 2;
  char pat[128];
  if (!fgets(pat, sizeof pat, stdin)) return 2;
  pat[strcspn(pat, "\r\n")] = '\0';
  CHECK(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
  RFNoc noc = { argv[1], pat, argv[2] };
  RFStore store;
  CHECK(rf_store_open(&store, argv[3]) == SQLITE_OK);
  CHECK(rf_noc_outbox_init(&store));
  const char *room = "!helm:fixture.test";
  const char *session = "1111111111111111111111111111111111111111111111111111111111111111";
  if (!strcmp(argv[4], "online")) {
    CHECK(rf_noc_floor(&noc, &store));
    CHECK(rf_noc_mess(&noc, &store));
    CHECK(rf_noc_history(&noc, &store, RF_FLOOR, session));
    CHECK(rf_noc_history(&noc, &store, RF_MESS, room));
    RFEntry entry;
    size_t n = 0;
    CHECK(rf_store_entries_at(&store, RF_MESS, room, 0, &entry, 1, &n) == SQLITE_OK && n == 1);
    CHECK(!strcmp(entry.id, "$helm-test"));
    CHECK(!strcmp(entry.reply_to, "$helm-root"));
    parts_seen.text[0] = 0;
    parts_seen.emoji_avail = 0;
    CHECK(rf_parts_walk(entry.parts, collect_text, NULL) == 0);
    CHECK(!strcmp(parts_seen.text, "A cached MESS message"));
    CHECK(parts_seen.emoji_avail);
  } else if (!strcmp(argv[4], "reset") || !strcmp(argv[4], "resume")) {
    int resume = !strcmp(argv[4], "resume");
    char old[RF_CURSOR_SIZE], current[RF_CURSOR_SIZE];
    CHECK(rf_store_cursor_get(&store, RF_FLOOR, old) == SQLITE_OK && *old);
    CHECK(rf_noc_floor(&noc, &store));
    CHECK(rf_store_cursor_get(&store, RF_FLOOR, current) == SQLITE_OK);
    CHECK(*current && strcmp(old, current));
    CHECK((strncmp(old, current, 36) == 0) == resume);
    RFThread row; size_t n = 0;
    CHECK(rf_store_threads_at(&store, RF_FLOOR, 0, &row, 1, &n) == SQLITE_OK && n == 1);
    CHECK(!strcmp(row.title, resume ? "Fixture FLOOR updated" : "Fixture FLOOR"));
    CHECK(rf_noc_history(&noc, &store, RF_FLOOR, session));
    puts(resume ? "FLOOR resumed in the same feed epoch" : "FLOOR reset to a new feed epoch");
  }
  if (!strcmp(argv[4], "send") || !strcmp(argv[4], "reconcile")) {
    int sending = !strcmp(argv[4], "send");
    const char *text = " Exact synthetic text ☕\n ";
    if (sending) CHECK(rf_noc_queue(&store, RF_MESS, room, text));
    CHECK(rf_noc_dispatch(&noc, &store));
    RFSend rows[2]; size_t n = 0;
    CHECK(rf_store_outbox(&store, RF_MESS, room, rows, 2, &n) == SQLITE_OK && n == 1);
    CHECK(!strcmp(rows[0].text, text));
    CHECK(rows[0].status == (sending ? RF_UNKNOWN : RF_ACCEPTED));
    puts(sending ? "Interrupted send persisted as unknown" : "Original MESS operation reconciled");
  }
  if (!strcmp(argv[4], "floor-write")) {
    const char *targets[] = { session, "" };
    for (size_t i = 0; i < 2; ++i) {
      CHECK(rf_noc_queue(&store, RF_FLOOR, targets[i], "Synthetic FLOOR text"));
      CHECK(rf_noc_dispatch(&noc, &store));
      RFSend row; size_t n = 0;
      CHECK(rf_store_outbox(&store, RF_FLOOR, targets[i], &row, 1, &n) == SQLITE_OK && n == 1);
      CHECK(row.status == RF_ACCEPTED);
    }
    puts("FLOOR reply and goal receipts persisted");
  }
  if (!strcmp(argv[4], "floor-compose")) {
    char text[3001];
    for (size_t i = 0; i < 2997; ++i) text[i] = i % 3 == 0 ? '"' : i % 3 == 1 ? '\\' : '\n';
    memcpy(text + 2997, "雪", sizeof "雪");
    CHECK(!rf_noc_queue_floor_action(&store, RF_NOC_STEER, session, "wrong", "agent-001", text));
    CHECK(sqlite3_exec(store.db, "CREATE TRIGGER reject_intent BEFORE INSERT ON noc_compose_actions "
                       "BEGIN SELECT raise(ABORT,'fixture failure'); END", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!rf_noc_queue_floor_action(&store, RF_NOC_PROMPT, session, NULL, NULL, "Not committed"));
    CHECK(sqlite3_exec(store.db, "DROP TRIGGER reject_intent", NULL, NULL, NULL) == SQLITE_OK);
    const RFNocCompose kinds[] = { RF_NOC_REPLY, RF_NOC_STEER, RF_NOC_PROMPT };
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i) {
      CHECK(rf_noc_queue_floor_action(&store, kinds[i], session, "request-helm", "agent-001", text));
      /* The job must survive relaunch before its first dispatch. */
      rf_store_close(&store);
      CHECK(rf_store_open(&store, argv[3]) == SQLITE_OK);
      CHECK(rf_noc_dispatch(&noc, &store));
    }
    RFSend rows[8]; size_t n = 0, matches = 0;
    CHECK(rf_store_outbox(&store, RF_FLOOR, session, rows, 8, &n) == SQLITE_OK);
    for (size_t i = 0; i < n; ++i) {
      CHECK(strcmp(rows[i].text, "Not committed"));
      if (!strcmp(rows[i].text, text)) {
        CHECK(rows[i].status == RF_ACCEPTED);
        ++matches;
      }
    }
    CHECK(matches == 3);
    CHECK(rf_noc_queue_floor_action(&store, RF_NOC_PROMPT, session, NULL, NULL, "Synthetic already in flight"));
    CHECK(sqlite3_exec(store.db, "UPDATE outbox SET state=1 WHERE body='Synthetic already in flight'",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(rf_noc_dispatch(&noc, &store));
    CHECK(!rf_noc_dispatch(&noc, &store));
    CHECK(rf_store_outbox(&store, RF_FLOOR, session, rows, 8, &n) == SQLITE_OK);
    matches = 0;
    for (size_t i = 0; i < n; ++i) if (!strcmp(rows[i].text, "Synthetic already in flight")) {
      CHECK(rows[i].status == RF_UNKNOWN);
      ++matches;
    }
    CHECK(matches == 1);
    puts("FLOOR composer preserves 3,000 bytes, persists intents, and does not replay uncertain prompts");
  }
  long count;
  CHECK(rf_store_thread_count(&store, RF_MESS, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_thread_count(&store, RF_FLOOR, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_entry_count(&store, RF_MESS, room, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_entry_count(&store, RF_FLOOR, session, &count) == SQLITE_OK && count == 1);
  rf_store_close(&store);
  curl_global_cleanup();
  puts("FLOOR/MESS projection checks passed");
  return 0;
}
