# MESS Chat V1 — shared HELM client

Acceptance: open a conversation at its newest message, read both sides and received artwork, type a reply and see it exactly once. Test with isolated data only; no live sends. Keep FLOOR independent. Sending attachments and Phase 4 actions are out of scope.

## 1. Timeline
- [x] Project verified account ownership through history, events and threads; store in SQLite. Never infer ownership from names.
- [x] Left/right bubbles, full wrapped text, variable heights, timestamps, date separators and grouping.
- [x] Start at latest, follow when pinned, preserve reading position on refresh and older history.

Verified with the host SDL snapshot, measured-row hit testing, long-body and anchor tests, Matrix identity tests and isolated history/thread fixture. Unverified send identities do not infer ownership.

## 2. Two-way text
- [x] Allow authorized MESS text; explain read-only rooms. Both platforms use the same NOC permissions.
- [x] Multiline composer, keyboard handling and independent drafts.
- [x] Optimistic outgoing messages, pending/failure states, durable reconciliation and safe retry.

Native and WASM share the same workflow (including both browser listeners). Room permissions still apply. Browser SQLite files persist in credential-scoped IndexedDB after context verification. One tab owns the database. A storage failure blocks dispatch. A lost ACK uses send-status first; exact event IDs retire local bubbles. Tests cover the status-404 retry path and scoped browser transport.

## 3. Received media
- [x] Request visible photos and stickers, aspect-fit textures, preserve captions, show loading and failure placeholders.
- [x] Render custom emoji inline and open images full-screen. Tap or Escape closes the viewer.

The existing 4 MiB decoded-RGBA limit still applies. Oversized originals without a suitable derivative and unsupported formats show an unavailable state, not an endless spinner.

## Interactive acceptance — 2026-12-26

### Standalone previews (local queue only)

- [x] Firefox and iOS 6 VM: native multiline editing, draft persistence across conversations, scrolling and reading-position restoration. Queue English, multiline Japanese and emoji messages, including rapid sends and sending from older history.
- [x] Firefox: Japanese conversion and candidate placement; wheel scrolling shows the fading indicator. iOS 6 VM: scrolling shows the indicator; Return adds a line, the keyboard leaves Send visible and tapping history dismisses it without sending.
- [x] After the display fixes: verify full-color, unclipped faces in a 2× Chromium message bubble and point-sized layout, artwork color and Japanese keyboard clearance on the iOS 6 VM.
- [ ] Recheck emoji edges and text sharpness in Firefox. Finish Japanese conversion/cancellation on iOS and native selection and clipboard checks on both targets.

### Chromium with isolated NOC (synthetic server records)

- [x] Fixture LINE: verify a standalone sticker and a pack emoji render in the original outgoing rows after reload, without resending. These were colored fixture squares, not a provider history echo.
- [x] Fixture MESS: inspect inline artwork, reaction counts, text fallback and the refused attachment's unavailable state.
- [x] Permanent rejection: Retry performed a status lookup and returned to Failed with one rejection and no delivery.
- [x] Offline: two messages drained in order after reconnection, each delivered once. SENT and connectivity updated without a reload; the rejected message stayed failed.
- [x] Lost acknowledgement: delay the response for 9.5 s with an 8 s client timeout. Verify one accepted operation, one delivery, a status lookup and final SENT without manual retry.
- [ ] Confirm Quote → original → both replies → Back restores the parent position. Compare oversized bodies and mixed-script wrapping on both targets.
- [ ] Check successful photo viewing and dismissal, service filters, unread markers, pack emoji inside mixed text and reconciliation when history echoes the artwork.
- [ ] Verify imported packs offline after a cold start and media clear on each platform. The host fixture covers the ownership classification and clear separately.
- [ ] Repeat connected artwork and recovery tests on iOS; kill/restart both clients during dispatch and check server effect counts.

### Usability follow-ups (deferred)

- [ ] Simplify quote/thread navigation, separate PACKS from the composer border, and distinguish a retry status check from an unknown delivery outcome.

## Automated verification
- [x] Add [isolated Chromium system tests](docs/SYSTEM-TESTS.md) with StrictDoc links and per-run evidence. These include draft recovery, send outcomes, pre-echo artwork, exact text echo, quote → both replies → Back, oversized bodies, photos, filters, arrival anchoring and synthetic FLOOR actions. These are not manual or iOS results.
- [x] Regress same-second insertion order and show in-flight sends before the HTTP response. Refresh the open picker after worker commits. Browsing an unimported pack no longer schedules its assets as permanently owned; explicit import promotes them.
- [x] MESS: 48 provider tests. HELM: `make -j4 test analyze`, including multi-height hit testing, viewport anchoring, viewer controls and echo reconciliation.
- [x] Isolated HTTPS NOC fixture, including interrupted sends, status lookups and retry.
- [x] WASM build, shared-intent and durability-barrier tests, two Chromium SDL tests. Both listeners fetched photo and inline emoji, reopened a cached room with history offline, and sent the restored draft once. The loopback test also reloaded after a lost ACK and verified status reconciliation. The protected test verified revocation.
- [x] Podman iOS preview build and analysis (`build/ios-preview/RefAIneryPreview.ipa`).
- [x] Host worker fixture: prefetch an imported pack without selecting its room; retain its bytes across database reopen and media clear. Host regressions cover outgoing artwork layout, UTF-16 offsets and scale-aware text caching.

## Remaining stress and device checks

- [ ] Exercise media and scrolling under memory pressure on iOS 6 and iOS 15. Verify oversized-photo derivatives, real browser storage pressure and cold-cache recovery. See [TODO.md](TODO.md) for the shared release gates.
