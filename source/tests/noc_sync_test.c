#include "noc_outbox.h"
#include "floor_permissions.h"
#include "noc_assets.h"
#include "noc_media.h"
#include "parts.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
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
  RFNoc noc = { argv[1], pat, argv[2], NULL };
  RFStore store;
  CHECK(rf_store_open(&store, argv[3]) == SQLITE_OK);
  CHECK(rf_noc_outbox_init(&store));
  const char *room = "!helm:fixture.test";
  const char *session = "1111111111111111111111111111111111111111111111111111111111111111";
  // @relation(RF-SWT-HELM-009, scope=range_start, role=Test)
  if (!strcmp(argv[4],"links")) {
    RFRoute r;
    CHECK(rf_route_parse("/mess/chats/~IWhlbG06Zml4dHVyZS50ZXN0/~JG91dHNpZGU",&r));
    CHECK(!strcmp(r.id[0],room) && !strcmp(r.id[1],"$outside"));
    CHECK(rf_noc_resolve(&noc,&store,&r,0)==1);
    char *body=rf_store_body(&store,RF_MESS,room,"",r.id[1]);
    CHECK(body && !strcmp(body,"Outside the history window"));
    sqlite3_free(body);
    strcpy(r.id[1],"$mismatch");
    CHECK(!rf_noc_resolve(&noc,&store,&r,0));
    strcpy(r.id[0],"!missing:fixture.test");
    strcpy(r.id[1],"$outside");
    CHECK(!rf_noc_resolve(&noc,&store,&r,0));
    r.kind=LINK_CARD;
    strcpy(r.id[0],session);
    strcpy(r.id[1],"2");
    strcpy(r.id[2],"1:000000");
    CHECK(rf_noc_resolve(&noc,&store,&r,0)==1);
    body=rf_store_body(&store,RF_FLOOR,session,"",r.id[2]);
    CHECK(body && !strcmp(body,"A cached FLOOR transcript"));
    sqlite3_free(body);
    rf_store_close(&store);
    curl_global_cleanup();
    puts("HELM cold links passed");
    return 0;
  }
  // @relation(RF-SWT-HELM-009, scope=range_end)
  if (!strcmp(argv[4], "online")) {
    CHECK(rf_noc_floor(&noc, &store));
    CHECK(rf_noc_mess(&noc, &store));
    /* Drain without selecting anything. Reopen before any detail request. */
    RFHistoryChange change;
    for (int i = 0; i < 32 && rf_noc_backfill(&noc, &store, 100, &change); ++i)
      CHECK(change.id[0]);
    rf_store_close(&store);
    CHECK(rf_store_open(&store, argv[3]) == SQLITE_OK);
    long cached = 0;
    CHECK(rf_store_entry_count(&store, RF_MESS, room, &cached) == SQLITE_OK && cached == 4);
    CHECK(rf_store_entry_count(&store, RF_FLOOR, session, &cached) == SQLITE_OK && cached == 1);
    CHECK(!rf_noc_backfill(&noc, &store, 100, &change));
    /* Detailed relations are still enriched on selection. */
    CHECK(rf_noc_history(&noc, &store, RF_MESS, room));
    RFEntry entries[3];
    size_t n = 0;
    CHECK(rf_store_entries_at(&store, RF_MESS, room, 0, entries, 3, &n) == SQLITE_OK && n == 3);
    /* Newest first: multi-part, denied media, then the original message. */
    CHECK(!strcmp(entries[0].id, "$helm-multi"));
    RFChatFlag positions[3];
    rf_chat_flags(&store,RF_MESS,room,"",entries,n,positions);
    CHECK(positions[0].seen && !positions[0].count && !positions[1].seen && !positions[1].count);
    CHECK(positions[2].count==1 && !strcmp(positions[2].names[0],"Ken"));
    CHECK(!entries[0].from_me && entries[2].from_me);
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
    /* Thread replies are fetched on the worker and committed with the
     * history; the fixture serves them across two relation pages, so this
     * also proves the bounded page-following. */
    long tcount = 0;
    CHECK(rf_store_thread_reply_count(&store, RF_MESS, room, "$helm-root", &tcount) == SQLITE_OK);
    CHECK(tcount == 2);
    RFEntry replies[4];
    size_t tn = 0;
    CHECK(rf_store_thread_replies_at(&store, RF_MESS, room, "$helm-root", 0, replies, 4, &tn) == SQLITE_OK);
    CHECK(tn == 2);
    /* Newest first: the second page's reply, then the first page's. */
    CHECK(!strcmp(replies[0].id, "$helm-reply-two"));
    CHECK(replies[0].key.time == 520);
    CHECK(!replies[0].from_me && replies[1].from_me);
    CHECK(!strcmp(replies[0].author, "Fixture replier"));
    CHECK(!strncmp(replies[0].text, "Second thread reply under the root", 34));
    char *whole = rf_store_body(&store, RF_MESS, room, "$helm-root", replies[0].id);
    CHECK(whole && strlen(whole) > 4200 && !strcmp(whole + strlen(whole) - 6, "雪END"));
    sqlite3_free(whole);
    CHECK(!strcmp(replies[1].id, "$helm-reply-one"));
    CHECK(replies[1].key.time == 510);
    CHECK(!strcmp(replies[1].text, "First thread reply under the root"));
    /* Replies live in their own table and never leak into entries. */
    RFEntry leaked;
    CHECK(rf_store_entry_get(&store, RF_MESS, room, "$helm-reply-one", &found, &leaked) == SQLITE_OK && !found);
    /* Other roots, unknown roots and FLOOR stay empty. */
    CHECK(rf_store_thread_reply_count(&store, RF_MESS, room, "$helm-test", &tcount) == SQLITE_OK);
    CHECK(tcount == 0);
    CHECK(rf_store_thread_reply_count(&store, RF_MESS, room, "$helm-missing", &tcount) == SQLITE_OK);
    CHECK(tcount == 0);
    CHECK(rf_store_thread_reply_count(&store, RF_FLOOR, session, "$helm-root", &tcount) == SQLITE_OK);
    CHECK(tcount == 0);
    puts("MESS reactions and thread replies committed with history");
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
    if (sending) CHECK(rf_noc_queue(&store, RF_MESS, room, text, NULL));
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
    CHECK(rf_noc_queue(&store, RF_MESS, room, "!fail helm", NULL));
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
      CHECK(rf_noc_queue(&store, RF_FLOOR, targets[i], "Synthetic FLOOR text", NULL));
      CHECK(rf_noc_dispatch(&noc, &store));
      RFSend row; size_t n = 0;
      CHECK(rf_store_outbox(&store, RF_FLOOR, targets[i], &row, 1, &n) == SQLITE_OK && n == 1);
      CHECK(row.status == RF_ACCEPTED);
    }
    CHECK(rf_noc_action(&noc,"wrap-up","/api/requests/request-helm/wrap-up",NULL)==RF_ACTION_ACCEPTED);
    CHECK(rf_noc_action(&noc,"cancel","/api/requests/request-helm/cancel",NULL)==RF_ACTION_ACCEPTED);
    CHECK(rf_noc_action(&noc,"read","/api/pi-sessions/read",NULL)==RF_ACTION_ACCEPTED);
    CHECK(rf_floor_config(&noc,&store));
    CHECK(rf_floor_responses(&noc,&store,session,0));
    puts("FLOOR reply, submission and operator routes accepted");
  }
  if (!strcmp(argv[4], "floor-compose")) {
    char text[3001];
    for (size_t i = 0; i < 2997; ++i) text[i] = i % 3 == 0 ? '"' : i % 3 == 1 ? '\\' : '\n';
    memcpy(text + 2997, "雪", sizeof "雪");
    CHECK(!rf_noc_queue_floor_action(&store, RF_NOC_STEER, session, "wrong", "agent-001", text));
    CHECK(fixture_permission(&store,session,"request-helm","agent-001",RF_NOC_PROMPT));
    CHECK(sqlite3_exec(store.db, "CREATE TRIGGER reject_intent BEFORE INSERT ON noc_compose_actions "
                       "BEGIN SELECT raise(ABORT,'fixture failure'); END", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!rf_noc_queue_floor_action(&store, RF_NOC_PROMPT, session, NULL, NULL, "Not committed"));
    CHECK(sqlite3_exec(store.db, "DROP TRIGGER reject_intent", NULL, NULL, NULL) == SQLITE_OK);
    const RFNocCompose kinds[] = { RF_NOC_REPLY, RF_NOC_STEER, RF_NOC_PROMPT };
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i) {
      CHECK(fixture_permission(&store,session,"request-helm","agent-001",kinds[i]));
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
  if (!strcmp(argv[4], "image-packs")) {
    const char *apple="!helm-imessage:fixture.test";
    char scope[RF_ID_SIZE], line[RF_ID_SIZE], flat[256];
    CHECK(rf_noc_mess(&noc,&store));
    CHECK(rf_store_pack_scope(&store,apple,scope)==1 && rf_pack_scope_valid(scope));
    CHECK(rf_store_pack_scope(&store,"!helm-line:fixture.test",line)==0 && !strcmp(line,scope));
    CHECK(rf_noc_packs(&noc,&store,scope));
    CHECK(rf_noc_pack_assets(&noc,&store,scope,"emoji-helmtest"));
    RFPack packs[RF_PAGE_MAX]; RFSection sections[RF_PAGE_MAX]; int total=0;
    CHECK(rf_store_sections(&store,scope,"emoji",5,0,12,packs,sections,&total)==1);
    CHECK(sections[0].count>0 && total>=3);
    RFArtworkOut out;
    rf_artwork_init(&out,flat,sizeof flat);
    CHECK(!rf_artwork_add_sticker(&out,packs[0].id,"emoji_grin"));
    CHECK(rf_noc_queue(&store,RF_MESS,apple,"",flat));
    RFSend row; size_t count=0;
    CHECK(rf_store_outbox(&store,RF_MESS,apple,&row,1,&count)==SQLITE_OK && count==1);
    CHECK(!strcmp(row.artwork,"[{\"pack\":\"emoji-helmtest\",\"asset\":\"emoji_grin\"}]"));
    rf_store_close(&store);
    curl_global_cleanup();
    puts("Shared account picker and standalone iMessage emoji queued without an offset");
    return 0;
  }
  // --- compose rich: LINE pack catalog / assets / gated import ---
  if (!strcmp(argv[4], "packs")) {
    /* The catalog and a pack's assets are fetched and staged on the worker;
     * the picker would read them back from committed state only. */
    long pack_count = 0;
    RFPack packs[4];
    size_t pn = 0;
    CHECK(rf_noc_packs(&noc, &store, room));
    CHECK(rf_store_pack_count(&store, room, &pack_count) == SQLITE_OK);
    CHECK(pack_count == 2);
    CHECK(rf_store_packs_at(&store, room, 0, packs, 4, &pn) == SQLITE_OK && pn == 2);
    /* Ordered by name: "Fixture Emoji" precedes "Fixture Hearts". The emoji
     * pack ships imported; the sticker pack does not yet. */
    CHECK(!strcmp(packs[0].id, "emoji-helmtest") && packs[0].imported == 1);
    CHECK(!strcmp(packs[1].id, "sticker-42") && packs[1].imported == 0);
    RFPackAsset assets[4];
    size_t an = 0;
    long asset_count = 0;
    CHECK(rf_noc_pack_assets(&noc, &store, room, "sticker-42"));
    CHECK(rf_store_pack_asset_count(&store, room, "sticker-42", &asset_count) == SQLITE_OK);
    CHECK(asset_count == 2);
    RFAsset preview = { .event = "pack:sticker-42/sticker_heart" };
    snprintf(preview.room, sizeof preview.room, "%s", room);
    CHECK(rf_asset_kind(&store, &preview) == RF_VISUAL);
    CHECK(rf_store_pack_assets_at(&store, room, "sticker-42", 0, assets, 4, &an) ==
          SQLITE_OK && an == 2);
    CHECK(!strcmp(assets[0].id, "sticker_heart") && !strcmp(assets[0].name, "Heart"));
    CHECK(!strcmp(assets[1].id, "sticker-star") && !strcmp(assets[1].name, "Star"));
    /* Pack media serves decodable PNGs through the worker-side pipeline. */
    RFResponse media = { 0 };
    char path[512];
    static const char *const pack_query =
      "id=%21helm%3Afixture.test&pack=sticker-42&asset=sticker_heart";
    (void)snprintf(path, sizeof path, "/api/mess/line-packs/media?%s", pack_query);
    CHECK(rf_noc_request(&noc, path, NULL, &media));
    CHECK(media.status == 200 && media.length > 8 &&
      !memcmp(media.data, "\x89PNG\r\n\x1a\n", 8));
    /* The fetch is the picker preview's first leg: the same bounded decode
     * the NOC worker runs turns the fetched bytes into an RGBA buffer the
     * render loop reaps into the picker's texture cache (the fixture's
     * solid-colour preview is 8x8). */
    unsigned char *rgba = NULL;
    int mw = 0, mh = 0;
    CHECK(rf_media_decode((const unsigned char *)media.data, media.length,
                          8 * 1024 * 1024, &rgba, &mw, &mh));
    CHECK(mw == 8 && mh == 8 && rgba);
    free(rgba);
    rf_noc_response_free(&media);
    /* Gating: an import POST without the mess-packs request header is refused
     * with 403 even though the two-key body is well-formed. */
    RFResponse denied = { 0 };
    CHECK(rf_noc_request(&noc, "/api/mess/line-packs",
                         "{\"id\":\"!helm:fixture.test\",\"pack\":\"sticker-42\"}",
                         &denied));
    CHECK(denied.status == 403);
    rf_noc_response_free(&denied);
    /* Importing an owned pack privately succeeds and refreshes the catalog's
     * imported flags, so the sticker pack now reads back imported. */
    CHECK(rf_noc_import_pack(&noc, &store, room, "sticker-42") == RF_ACTION_ACCEPTED);
    CHECK(rf_noc_pack_assets(&noc, &store, room, "sticker-42"));
    CHECK(rf_asset_kind(&store, &preview) == RF_OWNED);
    RFPack refreshed[4];
    size_t rn = 0;
    CHECK(rf_store_packs_at(&store, room, 0, refreshed, 4, &rn) == SQLITE_OK && rn == 2);
    int heart_imported = 0;
    for (size_t i = 0; i < rn; ++i)
      if (!strcmp(refreshed[i].id, "sticker-42")) heart_imported = refreshed[i].imported;
    CHECK(heart_imported == 1);
    /* An unknown pack id fails client-side validation before any request. */
    CHECK(rf_noc_import_pack(&noc, &store, room, "not-a-pack") == RF_ACTION_FAILED);
    puts("LINE pack catalog, assets, media and gated import committed");
  }
  // --- end compose rich ---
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
