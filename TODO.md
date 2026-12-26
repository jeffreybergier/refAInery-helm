# HELM 1.0 — finish existing workflows

Freeze new features until the shared SDL client is dependable. Legacy NOC is the behavior reference, not a pixel template. WASM and iOS ship the same SDL workflows. Retain legacy routing until cutover acceptance. Use isolated fixtures only. See `docs/SPEC.md` for the release contract.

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
- [ ] Verify the FLOOR toolbar and statistics paging on small iOS screens and compare mixed-card transcripts with legacy NOC.

## 2. Trustworthy lists

- [x] Remove the 256-session and 64-request cutoffs; expose oldest-first ordering and MESS unread markers.
- [x] Profile a 6,000-session SQLite refresh. Index run and parent lookups, link matching children once and sort the visible units with qsort.
- [ ] Measure on devices. The session projection is still materialized on the UI thread.
- [x] Reconcile replacement request sets, including removals. Refresh open cancel and wrap eligibility when status changes.
- [x] Disclose grouped subagents and open their transcripts, including children newer than the root.
- [ ] Verify queued-to-running transitions without reopening, sort options, unread filters and receipts against legacy NOC.

## 3. Dependable composition and actions

- [x] Use the same server and target authorization on both platforms. Supply JSON for cancel and wrap-up.
- [x] Use native multiline editing, selection, clipboard and IME in the browser and on iOS. Return inserts a newline; Ctrl/⌘+Enter sends in the browser. Preserve text when selecting a sticker.
- [x] Keep common combining, kana, flag and joined emoji sequences together when wrapping messages. Exercise synthetic IME cancellation/commit and paste through Chromium, and reject duplicate SDL composer input.
- [ ] Verify Japanese conversion, touch selection, keyboard placement and clipboard with real platform input on both targets.
- [x] Persist sticker and emoji bindings with per-conversation drafts. Block navigation and queueing when a draft write fails.
- [x] Exit the host process during dispatch and reopen SQLite for MESS, goals, replies, steering and ad-hoc prompts. Reconcile chat by status; reuse durable FLOOR payloads; leave uncertain prompts unknown without replay.
- [ ] Repeat kill/restart and reconnect on both target runtimes with isolated data. Check actual server effect counts.

## 4. Acceptance before lifting the freeze

- [ ] Regression tests for every fix. Exercise every visible control against isolated NOC, not just the model.
- [ ] Compare narrow phone, tablet and desktop workflows with legacy NOC. Test iOS VM and WASM independently, including live updates during composition.
- [ ] Exercise long histories, large lists, cold caches, slow connections, disconnects, credential expiry and storage pressure.
- [ ] Verify bounded memory, artwork caches, background replication, old-event invalidation, and scroll/frame latency on supported targets. Do not infer physical-device performance from a VM.
- [ ] Keep host tests and static analysis clean. Record target-specific gaps before release.

Defer mail, new modules, expanded media, additional themes, specialized controls, unrelated replication optimizations and retirement of legacy NOC. Prior engineering backlog is in Git history; release invariants still apply.
