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

## Verification
- [x] MESS: 48 provider tests. HELM: `make -j4 test analyze`, including multi-height hit testing, viewport anchoring, viewer controls and echo reconciliation.
- [x] Isolated HTTPS NOC fixture, including interrupted sends, status lookups and retry.
- [x] WASM build, shared-intent and durability-barrier tests, two Chromium SDL tests. Both listeners fetched photo and inline emoji, reopened a cached room with history offline, and sent the restored draft once. The loopback test also reloaded after a lost ACK and verified status reconciliation. The protected test verified revocation.
- [x] Podman iOS preview build and analysis (`build/ios-preview/RefAIneryPreview.ipa`).
- [ ] Device acceptance: verify native IME and keyboard placement, media appearance and scrolling under memory pressure on iOS. Oversized-photo derivatives and large browser cache pressure remain follow-up work. No real sends during verification.
