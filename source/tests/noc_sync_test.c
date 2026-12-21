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

/* Mirror of the render-loop projection: text and unavailable emoji become
 * inline text; available emoji are recorded by part index for artwork. */
typedef struct {
  char text[160];
  size_t used;
  int index, total;
  int emoji_at[8];
  unsigned char emoji_avail[8];
  int emoji_n;
} PartsSeen;

static int collect_parts(const RFPart *part, void *ctx)
{
  PartsSeen *seen = ctx;
  if (part->kind == 't' || (part->kind == 'e' && !part->avail)) {
    if (seen->used + part->len < sizeof seen->text) {
      memcpy(seen->text + seen->used, part->data, part->len);
      seen->used += part->len;
      seen->text[seen->used] = 0;
    }
  }
  if (part->kind == 'e' && seen->emoji_n < 8) {
    seen->emoji_at[seen->emoji_n] = seen->index;
    seen->emoji_avail[seen->emoji_n] = (unsigned char)part->avail;
    seen->emoji_n++;
  }
  seen->index++;
  seen->total++;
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
    RFEntry entries[3];
    size_t n = 0;
    CHECK(rf_store_entries_at(&store, RF_MESS, room, 0, entries, 3, &n) == SQLITE_OK && n == 3);
    /* Newest first: multi-part, denied media, then the original message. */
    CHECK(!strcmp(entries[0].id, "$helm-multi"));
    CHECK(!strcmp(entries[1].id, "$helm-denied"));
    CHECK(!strcmp(entries[2].id, "$helm-test"));
    CHECK(!strcmp(entries[2].reply_to, "$helm-root"));
    parts_seen.text[0] = 0;
    parts_seen.emoji_avail = 0;
    CHECK(rf_parts_walk(entries[2].parts, collect_text, NULL) == 0);
    CHECK(!strcmp(parts_seen.text, "A cached MESS message"));
    CHECK(parts_seen.emoji_avail);
    /* The denied message keeps text and its media marker; the fixture
     * refuses its media reference, so no artwork is ever staged. */
    CHECK(entries[1].media_available);
    CHECK(!strcmp(entries[1].media_kind, "image"));
    CHECK(!strcmp(entries[1].media_name, "refused.png"));
    CHECK(!entries[0].media_available && !entries[0].media_kind[0]);
    /* Multi-part projection: emoji at parts 1, 3 and 7 are available
     * artwork; the part-5 emoji is unavailable and falls back to text. */
    PartsSeen multi = { 0 };
    CHECK(rf_parts_walk(entries[0].parts, collect_parts, &multi) == 0);
    CHECK(multi.total == 9);
    CHECK(multi.emoji_n == 4);
    CHECK(multi.emoji_at[0] == 1 && multi.emoji_avail[0] == 1);
    CHECK(multi.emoji_at[1] == 3 && multi.emoji_avail[1] == 1);
    CHECK(multi.emoji_at[2] == 5 && multi.emoji_avail[2] == 0);
    CHECK(multi.emoji_at[3] == 7 && multi.emoji_avail[3] == 1);
    CHECK(!strcmp(multi.text, "Shift check cool \xe2\x9d\xa4" "break done"));
    /* Media routing: the unauthorized reference is refused with 403, the
     * multi-emoji parts serve decodable PNGs, unknown parts are 404. */
    static const char *const room_query = "id=%21helm%3Afixture.test";
    RFResponse media = { 0 };
    char path[256];
    (void)snprintf(path, sizeof path, "/api/mess/media?%s&event=%%24helm-denied", room_query);
    CHECK(rf_noc_request(&noc, path, NULL, &media));
    CHECK(media.status == 403);
    rf_noc_response_free(&media);
    (void)snprintf(path, sizeof path, "/api/mess/media?%s&event=%%24helm-multi&part=1", room_query);
    CHECK(rf_noc_request(&noc, path, NULL, &media));
    CHECK(media.status == 200 && media.length > 8 &&
      !memcmp(media.data, "\x89PNG\r\n\x1a\n", 8));
    rf_noc_response_free(&media);
    (void)snprintf(path, sizeof path, "/api/mess/media?%s&event=%%24helm-multi&part=5", room_query);
    CHECK(rf_noc_request(&noc, path, NULL, &media));
    CHECK(media.status == 404);
    rf_noc_response_free(&media);
    /* Reply inspector: the quoted root resolves from committed state. */
    int found = 0;
    RFEntry root;
    CHECK(rf_store_entry_get(&store, RF_MESS, room, entries[2].reply_to,
                             &found, &root) == SQLITE_OK);
    CHECK(found && !strcmp(root.id, "$helm-root"));
    CHECK(!strcmp(root.author, "Fixture root"));
    CHECK(!strcmp(root.text, "The quoted root message"));
    CHECK(rf_store_entry_get(&store, RF_MESS, room, "$helm-missing",
                             &found, &root) == SQLITE_OK && !found);
    /* Reactions are fetched on the worker and committed with the history. */
    RFReaction reactions[8];
    size_t rn = 0;
    long rcount = 0;
    CHECK(rf_store_reaction_count(&store, RF_MESS, room, "$helm-test", &rcount) == SQLITE_OK);
    CHECK(rcount == 3);
    CHECK(rf_store_reactions_at(&store, RF_MESS, room, "$helm-test", reactions, 8, &rn) == SQLITE_OK);
    CHECK(rn == 3);
    CHECK(!strcmp(reactions[0].id, "$helm-react-alpha"));
    CHECK(!strcmp(reactions[0].sender, "@alice:fixture.test"));
    CHECK(!strcmp(reactions[0].key, "\xf0\x9f\x91\x8d")); /* thumbs up */
    CHECK(!strcmp(reactions[1].id, "$helm-react-beta"));
    CHECK(!strcmp(reactions[2].id, "$helm-react-gamma"));
    CHECK(!strcmp(reactions[2].key, "\xf0\x9f\x8e\x89")); /* party popper */
    /* FLOOR sessions have no reactions. */
    CHECK(rf_store_reaction_count(&store, RF_FLOOR, session, "$helm-test", &rcount) == SQLITE_OK);
    CHECK(rcount == 0);
    puts("MESS reactions committed with history");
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
  if (!strcmp(argv[4], "fail")) {
    /* Send-status slice: a send the synthetic provider definitely rejects
     * must settle in RF_FAILED with the receipt preserved, and the failed
     * operation must remain a single durable row. */
    CHECK(rf_noc_queue(&store, RF_MESS, room, "!fail helm"));
    CHECK(rf_noc_dispatch(&noc, &store));
    RFSend rows[8];
    size_t n = 0;
    CHECK(rf_store_outbox(&store, RF_MESS, room, rows, 8, &n) == SQLITE_OK && n == 2);
    int failed = 0;
    for (size_t i = 0; i < n; ++i)
      if (rows[i].status == RF_FAILED && !strcmp(rows[i].text, "!fail helm")) ++failed;
    CHECK(failed == 1);
    puts("Rejected send settled as failed");
  } else if (!strcmp(argv[4], "failretry")) {
    /* Retry contract: the tap-level retry only flips the guarded store
     * transition FAILED -> UNKNOWN on the SAME persisted row; the existing
     * dispatch machinery then runs the SPEC status lookup and re-dispatches
     * the same operationId and payload only if the lookup says it never
     * landed. The fixture ledger still knows the failed operation, so the
     * lookup answers "failed" and the row stays failed — no second send. */
    RFSend rows[8];
    size_t n = 0;
    CHECK(rf_store_outbox(&store, RF_MESS, room, rows, 8, &n) == SQLITE_OK && n == 2);
    char op[RF_OPERATION_SIZE] = "";
    for (size_t i = 0; i < n; ++i)
      if (rows[i].status == RF_FAILED && !strcmp(rows[i].text, "!fail helm"))
        (void)snprintf(op, sizeof op, "%s", rows[i].operation);
    CHECK(op[0]);
    CHECK(rf_store_send_state(&store, op, RF_FAILED, RF_UNKNOWN) == SQLITE_OK);
    /* Retrying an already re-queued operation is NOTFOUND, not a duplicate. */
    CHECK(rf_store_send_state(&store, op, RF_FAILED, RF_UNKNOWN) == SQLITE_NOTFOUND);
    CHECK(rf_noc_dispatch(&noc, &store));
    n = 0;
    CHECK(rf_store_outbox(&store, RF_MESS, room, rows, 8, &n) == SQLITE_OK && n == 2);
    int kept = 0;
    for (size_t i = 0; i < n; ++i)
      if (!strcmp(rows[i].operation, op))
        kept = rows[i].status == RF_FAILED;
    CHECK(kept); /* lookup said failed; the operation stayed, not duplicated */
    puts("Retry reused the failed operation after a status lookup");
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
  CHECK(rf_store_thread_count(&store, RF_MESS, &count) == SQLITE_OK && count == 3);
  CHECK(rf_store_thread_count(&store, RF_FLOOR, &count) == SQLITE_OK && count == 1);
  CHECK(rf_store_entry_count(&store, RF_MESS, room, &count) == SQLITE_OK && count == 4);
  CHECK(rf_store_entry_count(&store, RF_FLOOR, session, &count) == SQLITE_OK && count == 1);
  // --- service-filter fixture: provider-filtered windows over committed state ---
  {
    const char *svc_ids[] = { "!helm-line:fixture.test", "!helm-imessage:fixture.test", room };
    const char *svc_providers[] = { "line", "imessage", "matrix" };
    RFThread row;
    size_t n = 0;
    for (size_t i = 0; i < 3; ++i) {
      CHECK(rf_store_thread_count_service(&store, RF_MESS, svc_providers[i], &count) == SQLITE_OK);
      CHECK(count == 1);
      CHECK(rf_store_threads_at_service(&store, RF_MESS, svc_providers[i], 0,
                                        &row, 1, &n) == SQLITE_OK && n == 1);
      CHECK(!strcmp(row.id, svc_ids[i]));
      CHECK(!strcmp(row.provider, svc_providers[i]));
    }
    CHECK(rf_store_thread_count_service(&store, RF_MESS, NULL, &count) == SQLITE_OK && count == 3);
    CHECK(rf_store_thread_count_service(&store, RF_MESS, "", &count) == SQLITE_OK && count == 3);
    CHECK(rf_store_thread_count_service(&store, RF_MESS, "sms", &count) == SQLITE_OK && count == 0);
    CHECK(rf_store_threads_at_service(&store, RF_MESS, "line", 0, &row, 4,
                                      &n) == SQLITE_OK && n == 1);
    CHECK(rf_store_threads_at_service(&store, RF_MESS, "line", 1, &row, 4,
                                      &n) == SQLITE_OK && n == 0);
  }
  // --- end service-filter fixture ---
  rf_store_close(&store);
  curl_global_cleanup();
  puts("FLOOR/MESS projection checks passed");
  return 0;
}
