# HELM 1.0 — finish existing workflows

Freeze new features until the shared SDL client is dependable. WASM and iOS ship the same workflows. HELM is the sole application UI at the NOC root. Use isolated fixtures for automated tests and mutations; no live sends. The user authorized a read-only Chromium walkthrough of deployed FLOOR. See [the release contract](docs/SPEC.md) and [system test guide](docs/SYSTEM-TESTS.md).

## Acceptance checkpoint — 2026-12-27

The visual design and MESS filter decisions are settled. Checked items below identify their evidence: design approval, deployed read-only inspection, isolated tests or device interaction. A build or fixture pass is not connected device acceptance.

1. **Done: read-only walkthrough of deployed FLOOR in Chromium.** The user accepted the walkthrough after the older timestamp fix was deployed. Defer the isolated operator, live-update and device checks below.
2. Finish MESS media and recovery checks. Repeat connected workflows on iOS. The iOS 6 VM standalone run did not test delivery; iOS 15 ARM64 acceptance remains open.
3. Complete shared device, storage and recovery checks.

### Shared appearance and navigation

- [x] Adopt Cleanroom and After Hours in the shared SDL client. The two themes were approved; Chromium verified theme persistence across reload. Both real rooms open from the animated factory. The iOS 6 VM received a standalone visual check of the initial redesign (`583ec13`, `98e2a41`).
- [x] Verify desktop home → list → detail → home at 1180 logical pixels. Home starts centered, moves left to make room and recenters on close. Desktop uses ×; compact screens retain Back. Draw the separator on the incoming panel, never beside solo home.
- [x] Remove the After Hours elevator and rail. Verify Font Awesome icons, compact actor rows and unread styling in both themes at 2× in Chromium. Host tests cover native-resolution dot and ring edges (`708435a`).
- [x] Verify the original Home → MESS → Chats → conversation and Home → MESS → Mail → account → mailbox → message as independent desktop panes. Check compact Back, desktop close and retained parent scrolling in Chromium and compact navigation on the iOS 6 VM.
- [ ] Recheck toolbar spacing and transitions outside Mail on small iOS screens, and all workspaces on a tablet.

## FLOOR — goals as conversations

### Implemented and reviewed in Chromium

- [x] Show one row per goal or standalone Pi conversation with a message preview, activity age, status and unread marker. Include child matches and unread state without disclosure rows. Keep Goals/Pi/All, creation-time sorting, unread filtering, Find and the inline goal composer.
- [x] Use attributed chat bubbles, four-line previews with a full-text reader, compact tools, delegation events, muted thinking and failure styling. Activity and Thinking can include timestamped child output already in the cache.
- [x] Place View, Agents, Stats and More below the composer. Retain transcript tiers and ordering. Switch between grouped transcripts, including children newer than the root, without transferring root-only actions.
- [x] Open Stats immediately and process large responses off the render thread. Review per-agent and combined activity bars, event markers, delegation spans, token mix, costs, models and tools. Inspect bars and spans by tapping.
- [x] Review the [FLOOR design](docs/FLOOR-CHAT.md) with fictional conversations in Chromium (`95bef48`). Keep the existing design for now.

### Connected Chromium walkthrough — fixes deployed

- [x] Stop text flickering at 2× by protecting visible labels from eviction and drawing overflow without caching it. The 4 MiB cache limit remains. The user no longer saw the flicker after deployment (`8c03a67`).
- [x] Fall back to modification time when submission and first activity are missing. All 437 standalone Pi sessions inspected lacked creation dates and previously sorted by ID in both directions (`d08072a`).
- [x] Replace cycling controls with Goals/Pi/All and Newest/Oldest menus. Use a persistent Unread checkbox and sentence case on the FLOOR list (`a4e7b20`).
- [x] Give Find a native single-line browser input and iOS `UITextField`. Filter only committed text and keep the query separate from goal drafts (`54d90d9`).
- [x] Show the complete local date and time for FLOOR activity from previous years. Verify the timestamp fits beside the title at 320 px; deployed and confirmed by the user (`e1f6031`).

### Connected and device checks

January 2, 2027 partial walkthrough (`27059e9`): all nine isolated Chromium FLOOR scenarios and all eight operator tests passed. A connected, disposable ARMv7 iOS 6 app switched to Pi, opened the synthetic transcript and displayed the fixture Stats (42 records, 5 s). The deployed browser opened FLOOR, and read-only NOC requests returned a live multi-agent goal's transcript tiers and statistics; the production canvas did not expose controls to the browser CLI, so this was not a live UI-to-API comparison. No deployed mutations were performed.

- [x] The user completed and accepted the manual read-only walkthrough in deployed Chromium, including the planned list and conversation review. This is user acceptance, not an automated UI-to-API comparison or a record of individual IME and live-update cases.
- [x] Isolated Chromium verifies closing Find restores the goal draft (FLOOR system scenarios).
- [ ] Verify native Find selection, paste, undo and real Japanese conversion/cancellation on both targets as dedicated checks; repeat draft restoration on iOS.
- [ ] Watch a queued goal become a running conversation without reopening. Check scope, creation order, unread filters, receipts and Find as children update.
- [x] Isolated Chromium scenarios exercise goal submission and targeted reply; operator scenarios cover historical permissions, steering, participant switching, statistics and bulk Read. See [FLOOR verification notes](tasks/floor-conversation/verification.md).
- [ ] Finish the synthetic operator matrix on both targets: ad-hoc prompts, per-session Read, wrap-up, confirmed cancellation, draft isolation, disabled/forbidden paths and exact server effects. Repeat the browser-covered controls on iOS.
- [ ] Compare mixed-card transcripts with the NOC API. Check tier changes, child backfill, ordering and reader position during live updates.
- [ ] Verify the composer, bottom toolbar, participant switching, chart scrolling and tap targets on small iOS screens. Compare individual and combined statistics with the NOC API.

## MESS — Chats

Acceptance: open at the newest message, read both sides and received artwork, type a reply and see it exactly once. Single-photo sending landed separately (`2e8ec81`); arbitrary chat attachments remain out of scope.

### Implemented

- [x] Store verified account ownership from history, events and threads in SQLite. Never infer ownership from names or unverified send identities. Show grouped left/right bubbles, wrapped text, variable heights, timestamps and date separators.
- [x] Explain read-only rooms and allow authorized text with independent multiline drafts. Keep PACKS/CLEAR below the composer, aligned to its outer edges. Service filters moved to the MESS menu.
- [x] Show optimistic outgoing messages, pending and failure states. Check send status before retrying a lost acknowledgement; retire local bubbles by exact event ID. Cover status-404 retry and scoped browser transport.
- [x] Load visible photos and stickers, preserve aspect ratios and captions, render inline custom emoji and support full-screen viewing with tap or Escape to dismiss. Show loading and failure states. Unsupported originals or those exceeding the 4 MiB decoded-RGBA limit without a suitable derivative show as unavailable.
- [x] Preserve same-second insertion order and show in-flight sends before the HTTP response. Refresh the open picker after worker commits. Browsing a pack does not permanently retain its assets; explicit import promotes them.

### Chat destinations and explicit Read

- [x] Supersede the original service chips with All Chats, LINE and Messages destinations in MESS. Use the selected scope or link, not the previous filter preference. Count unread conversations using the list receipt rules. See [MESS menus](spec/SPEC-mess-menus.md).

- [x] Replace the Matrix tab with **ALL | LINE | Messages**. Combine iMessage and SMS without merging conversations. Show service badges in ALL and remove redundant title suffixes, including `(iMessage)` on SMS. Chromium fixtures verified filter persistence, SMS history targeting and LINE send targeting (`71fb5c8`).
- [x] Check deployed read-only metadata: 35 rooms at inspection, 4 LINE and 31 Messages (17 iMessage, 14 SMS). Classify SMS by bridge protocol, not title. Unclassified Matrix rooms remain in ALL.
- [x] Separate scrolling and restoration from **Read**. Isolated Chromium verified no automatic acknowledgement, disabled Read after success, re-enabling on arrival in the open chat, and retry availability on failure. Synthetic Matrix tests checked public and private receipts plus the personal marker for the same event (`3f259ed`).
- [ ] Verify marker propagation between two isolated clients and repeat on iOS. Actual LINE/iMessage receipt forwarding is unverified; do not test by acknowledging real conversations.

### Interactive results — standalone previews (local queue only)

- [x] Firefox and iOS 6 VM: native multiline editing, independent draft persistence, scrolling, fading indicators and reading-position restoration. Queue English, multiline Japanese and emoji messages, including rapid sends and sending from older history.
- [x] Firefox: Japanese conversion and candidate placement. iOS 6 VM: Return adds a line, the keyboard leaves Send visible and tapping history dismisses it without sending or losing the draft.
- [x] Verify full-color, unclipped faces in a 2× Chromium bubble and point-sized layout, artwork color and Japanese keyboard clearance on the iOS 6 VM.
- [ ] Recheck emoji edges and text sharpness in Firefox.

### Interactive results — Chromium with isolated NOC

- [x] Fixture LINE: standalone sticker and pack emoji render in their original outgoing rows after reload without resending. These were colored fixture squares, not a provider history echo.
- [x] Fixture MESS: inspect inline artwork, reaction counts, text fallback and the refused attachment's unavailable state.
- [x] Permanent rejection: Retry checked status and returned to Failed with one rejection and no delivery.
- [x] Offline: two messages drained in order after reconnect, each delivered once. SENT and connectivity updated without reload; the rejected message stayed failed.
- [x] Lost acknowledgement: delay the response for 9.5 s with an 8 s timeout. Confirm one accepted operation, one delivery, a status lookup and final SENT without manual retry.

### Remaining interactive checks

- [ ] Compare oversized bodies, quoted roots, thread replies and mixed-script wrapping on both targets.
- [x] Isolated Chromium exercises photo expansion and dismissal (MESS media system scenarios).
- [ ] Repeat photo viewing and dismissal on native iOS; verify pack emoji in mixed text and reconciliation with a real provider history echo.
- [ ] Verify imported packs offline after a cold start and after media clear on each platform. Repeat connected artwork and recovery tests on iOS.
- [x] Implement bounded chat display renditions and thumbnail repair ([rendition checklist](tasks/chat-renditions/todo.md)); the broader shared image pipeline has [partial verification](../refAInery-spec/requirements/helm-image-verification.sdoc).
- [ ] Verify oversized-photo derivatives under memory pressure, including scrolling on iOS 6 and iOS 15. Finish cross-target image pipeline acceptance: interrupted migration, real decode/pixel parity and matched physical frame timing during live sync.

## MESS — Mail

### Implemented and checked with synthetic mail

- [x] Promote role-identified inboxes into MESS. Retain all accounts under Mailboxes, show mirrored unread totals and preserve triage on either path.
- [x] iOS 6 VM, 2026-12-30: verified All Chats, LINE, combined SMS/iMessage, direct inbox and Back with an isolated NOC. Opening a message left it unread. Explicit Read changed the inbox count from 17 to 16 on both paths; reading the LINE conversation cleared its count and reduced All Chats from 4 to 3.
- [x] Separate Mail from Chats. Read committed local mail offline and synchronize in the background, with older pages and missing bodies available on demand.
- [x] Group special mailboxes by role with distinct icons. Keep annual archives ordinary. Show unread styling in the list and a scrolling message pane; opening mail never marks it read.
- [x] Pin Delete, Archive, Reply, Forward and Read/Unread to the reader. Verify targeting, Trash confirmation, read-only accounts and list updates in Chromium. Check spacing, confirmation and explicit Read on the iOS 6 VM.
- [x] In Chromium, verify separate reply and forward drafts, review including forwarded attachments, queue acceptance and draft retention without automatic retry after an uncertain result.

### Remaining Mail work

- [ ] Repeat reply, forward, draft recovery and review/queue with an isolated NOC on iOS. Verify cross-client reconciliation after moves and read changes.
- [x] Shared HELM has scoped thread navigation and canonical Markdown bodies (including converted HTML) with revision-bound continuation. Incoming attachments open on demand with shared previews or platform handoff (`12a8fd8`, `19a6db7`, `32b5d97`, `caf2306`).
- [ ] Close target acceptance for long/HTML bodies and exact attachment bytes, limits, stale selection and handoff across iOS, Mac and WASM. See the [attachment handoff contract](../refAInery-spec/requirements/SPEC-mail-attachment-handoff.md).
- [ ] Surface scoped search and coverage, flag/unflag, reversible move/restore and outbox status in HELM. MESS/NOC already expose the corresponding API capabilities.
- [ ] Add HELM new mail, Cc/Bcc, Reply All, larger drafts and outbound attachment selection. Keep explicit review before queueing.

## Shared release checks

### Reading, lists and storage

- [x] Store full incoming FLOOR text blocks and MESS message text separately from bounded previews. Replay old cached history once, store separately fetched thread replies and fall back to message text when rich parts overflow.
- [x] Start at latest, follow the pinned tail, anchor on prepend/append and restore the parent after thread browsing. Persist event and inset per conversation in shared SQLite. Host SDL covers same-count reorder, anchor deletion with simultaneous prepend and resize during reading.
- [x] Show initial connection, empty lists and failed refreshes. Track list and selected history refreshes independently. Distinguish offline, authorization failure, empty transcripts and stale detail data.
- [x] Remove the 256-session and 64-request cutoffs. Profile a 6,000-session SQLite refresh, index run and parent lookups, link matching children once and sort visible units with qsort. Reconcile request removals and refresh open cancel/wrap eligibility when status changes.
- [x] Persist browser SQLite files in credential-scoped IndexedDB after context verification, with one owning tab. Exercise sparse writes and a simulated quota abort on an 8 MiB cache. Hold dispatch until failed blocks and intervening edits commit.
- [ ] Verify live removals during touch scrolling on both targets. Stress real browser quota exhaustion, cold reloads and reading restoration after offline deletion.
- [ ] Measure large-list refresh on devices. The session projection is still materialized on the UI thread.

### Composition and recovery

- [x] Apply the same server and target permissions on both platforms. Supply JSON for cancel and wrap-up. Use native multiline editing, selection, clipboard and IME. Return inserts a newline; Ctrl/⌘+Enter sends in the browser.
- [x] Keep common combining, kana, flag and joined emoji sequences together when wrapping. Test synthetic IME cancellation/commit and paste in Chromium; reject duplicate SDL composer input.
- [x] Preserve text during sticker selection and persist sticker/emoji bindings with per-conversation drafts. Block navigation and queueing when a draft write fails.
- [x] Exit the host process during dispatch and reopen SQLite for MESS, goals, replies, steering and ad-hoc prompts. Reconcile chat by status, reuse durable FLOOR payloads and leave uncertain prompts unknown without replay.
- [ ] Finish real Japanese conversion and cancellation on iOS, native selection and clipboard on both targets, and edits during live updates.
- [ ] Kill and restart both clients during dispatch. Repeat reconnect tests on iOS and exercise FLOOR recovery on both targets. Check server effect counts separately from UI status.

## Automated verification

### December 27 regression pass

- [x] Isolated Chromium: verify the combined Messages filter, LINE target persistence, manual Read and photo expansion/dismissal. Check newest/oldest navigation, reload, arrivals at the bottom and while scrolled back, and Quote → both replies → Back (MESS 030–035, 038 and smoke tests). A failing parent-position check exposed a jump after returning from replies. Restore the measured row and inset instead of assuming uniform heights; host and Chromium regressions passed after the fix.
- [x] Isolated Chromium FLOOR 001–007: scope, sort, Unread, Find, draft restoration, submission, narrow transcript layout, tier/order, statistics and targeted reply. These do not replace the connected walkthrough or real IME checks.
- [x] Retire the standalone design studies and old FLOOR disclosure rows. Keep children in the Agents picker; release request snapshots after projection. Host tests and analysis passed, including participant switching. Session-model address and undefined-behavior sanitizer checks passed. Home and chat fixture snapshots matched the pre-cleanup images byte for byte.
- [x] Host tests and analysis, iOS and WASM builds, 13 isolated Chromium smoke tests, five browser/transport tests, umbrella suites (355 FLOOR, 151 NOC, 52 MESS, one integration test) and StrictDoc validation passed.

### Earlier regression coverage

- [x] Native Find (`54d90d9`): synthetic Chromium IME, selection replacement and Ctrl+Enter isolation. Interactive iOS checks remain open above.
- [x] Isolated NOC: offline history, draft recovery and media on both listeners, lost-acknowledgement recovery on loopback and revocation on the protected listener.
- [x] Host: imported-pack prefetch and persistence, ownership, artwork layout, UTF-16 offsets and scale-aware text caching. See the [system test guide](docs/SYSTEM-TESTS.md) for scenario coverage.

## Before lifting the freeze

- [ ] Add regression tests for every fix. Exercise every visible control against isolated NOC, not just the model.
- [ ] Compare narrow phone, tablet and desktop workflows. Test iOS VM and WASM independently, including live updates during composition.
- [ ] Exercise long histories, large lists, cold caches, slow connections, disconnects, credential expiry and storage pressure.
- [ ] Verify bounded memory, artwork caches, background replication, old-event invalidation and scroll/frame latency. Do not infer physical-device performance from a VM.
- [ ] Keep host tests and static analysis clean. Record target-specific gaps before release.

## Deferred

- [x] Replace the old quote inspector with a shared sheet and explicit Thread and Done actions (`8d1629e`). Distinguish confirmed failures with a retry action from non-actionable unknown outcomes (`745934b`). Native visual verification remains in the [presentation checklist](tasks/todo.md).

Defer new modules, expanded media, additional themes, specialized controls and unrelated replication optimizations. Prior engineering backlog is in Git history; release invariants still apply.
