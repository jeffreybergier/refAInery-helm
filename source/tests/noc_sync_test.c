#include "noc_outbox.h"
#include "parts.h"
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
    /* Reply inspector: the quoted root resolves from committed state. */
    int found = 0;
    RFEntry root;
    CHECK(rf_store_entry_get(&store, RF_MESS, room, entry.reply_to,
                             &found, &root) == SQLITE_OK);
    CHECK(found && !strcmp(root.id, "$helm-root"));
    CHECK(!strcmp(root.author, "Fixture root"));
    CHECK(!strcmp(root.text, "The quoted root message"));
    CHECK(rf_store_entry_get(&store, RF_MESS, room, "$helm-missing",
                             &found, &root) == SQLITE_OK && !found);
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
  long count;
  CHECK(rf_store_thread_count(&store, RF_MESS, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_thread_count(&store, RF_FLOOR, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_entry_count(&store, RF_MESS, room, &count) == SQLITE_OK && count == 2);
  CHECK(rf_store_entry_count(&store, RF_FLOOR, session, &count) == SQLITE_OK && count == 1);
  rf_store_close(&store);
  curl_global_cleanup();
  puts("FLOOR/MESS projection checks passed");
  return 0;
}
