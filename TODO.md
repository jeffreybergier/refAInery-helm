# HELM 1.0 — finish existing workflows

Freeze new features until the shared SDL client is dependable. Legacy NOC is the behavior reference, not a pixel template. WASM and iOS ship the same SDL workflows. Retain legacy routing until cutover acceptance. Use isolated fixtures only. See `docs/SPEC.md` for the release contract.

## Acceptance checkpoint — 2026-12-26

See [TODO2.md](TODO2.md) for MESS results by platform. Checked implementation and automated tests below do not imply interactive acceptance on both targets. All sends used synthetic data. Legacy routing remains in place.

- [x] Firefox and iOS 6 VM, standalone: draft persistence, multiline queueing, reading position and fading scroll indicators. Standalone queueing does not test delivery.
- [x] Chromium, isolated NOC: outgoing LINE artwork, permanent rejection and retry, offline queue drain and lost-ack recovery. Server records confirmed no duplicate effects in these runs.
- [ ] **Next: interactive FLOOR walkthrough.** Start with Goals/Pi/All, sorting, unread filtering and FIND. Open Fixture FLOOR, test transcript controls and Stats, then exercise authorized actions against synthetic targets only.
- [ ] Complete the remaining MESS checks in TODO2.md and repeat connected workflows on iOS. The iOS 6 standalone preview is not a connected test; iOS 15 ARM64 acceptance is still open.

## 1. Reading first

- [x] Store full incoming FLOOR text blocks and MESS message text separately from bounded previews. Tap a row to page through its body and use Quote for reply context.
- [x] Schedule a one-time replay of old cached history. Store complete separately fetched thread replies and fall back to message text when rich parts overflow.
- [ ] Compare recovered oversized messages, quoted roots, thread replies and mixed-script wrapping on both targets.
- [x] Anchor a scrolled timeline on prepend/append, follow the pinned tail and restore the parent position after thread browsing.
- [x] Host SDL regressions for same-count reorder, anchor deletion with a simultaneous prepend, and resize during reading.
- [ ] Verify live removals during touch scrolling on both targets.
- [x] Persist timeline event/inset per conversation in shared SQLite. Verify scope checks, cached rooms, draft reload and lost-ack recovery on browser fixtures.
- [x] Exercise sparse writes and a simulated quota abort on an 8 MiB browser cache. Hold dispatch until the failed blocks and intervening edits commit.
- [ ] Stress real browser quota exhaustion, cold reloads and reading restoration after offline deletion.
- [x] Show initial connection, empty lists, read-only state and failed list refreshes.
- [x] Track list and selected history refreshes independently. Distinguish offline, authorization failure, empty transcripts and stale detail data.

- [x] Add FLOOR transcript tier and order controls. Open Stats immediately and handle large responses off the render thread.
- [ ] Verify the FLOOR chat toolbar, participant switching and chart scrolling on small iOS screens and compare mixed-card transcripts with legacy NOC.

## 2. Trustworthy lists

- [x] Remove the 256-session and 64-request cutoffs; expose oldest-first ordering and MESS unread markers.
- [x] Profile a 6,000-session SQLite refresh. Index run and parent lookups, link matching children once and sort the visible units with qsort.
- [ ] Measure on devices. The session projection is still materialized on the UI thread.
- [x] Reconcile replacement request sets, including removals. Refresh open cancel and wrap eligibility when status changes.
- [x] Keep one inbox row per goal and open grouped transcripts through Agents, including children newer than the root.
- [ ] Verify queued-to-running transitions without reopening, sort options, unread filters and receipts against legacy NOC.

## 3. Dependable composition and actions

- [x] Use the same server and target authorization on both platforms. Supply JSON for cancel and wrap-up.
- [x] Use native multiline editing, selection, clipboard and IME in the browser and on iOS. Return inserts a newline; Ctrl/⌘+Enter sends in the browser. Preserve text when selecting a sticker.
- [x] Keep common combining, kana, flag and joined emoji sequences together when wrapping messages. Exercise synthetic IME cancellation/commit and paste through Chromium, and reject duplicate SDL composer input.
- [x] Firefox: confirm Japanese conversion and candidate placement. iOS 6 VM: verify native multiline scrolling, keyboard clearance and tap-history dismissal without losing the draft.
- [ ] Finish real-input coverage: Japanese conversion and cancellation on iOS, native selection and clipboard on both targets, and edits during live updates.
- [x] Persist sticker and emoji bindings with per-conversation drafts. Block navigation and queueing when a draft write fails.
- [x] Exit the host process during dispatch and reopen SQLite for MESS, goals, replies, steering and ad-hoc prompts. Reconcile chat by status; reuse durable FLOOR payloads; leave uncertain prompts unknown without replay.
- [x] Chromium MESS: reconnect with two queued messages and recover a delayed acknowledgement; verify order and server effect counts.
- [ ] Kill and restart the client during dispatch on both targets. Repeat reconnect tests on iOS and exercise FLOOR recovery on both. Check actual server effect counts separately from UI status.

## 4. Acceptance before lifting the freeze

- [ ] Regression tests for every fix. Exercise every visible control against isolated NOC, not just the model.
- [ ] Compare narrow phone, tablet and desktop workflows with legacy NOC. Test iOS VM and WASM independently, including live updates during composition.
- [ ] Exercise long histories, large lists, cold caches, slow connections, disconnects, credential expiry and storage pressure.
- [ ] Verify bounded memory, artwork caches, background replication, old-event invalidation, and scroll/frame latency on supported targets. Do not infer physical-device performance from a VM.
- [ ] Keep host tests and static analysis clean. Record target-specific gaps before release.

Defer mail, new modules, expanded media, additional themes, specialized controls, unrelated replication optimizations and retirement of legacy NOC. Prior engineering backlog is in Git history; release invariants still apply.
