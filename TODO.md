# HELM 1.0 — finish existing workflows

Freeze new features until the shared SDL client is dependable. Legacy NOC is the behavior reference, not a pixel template. WASM and iOS ship the same SDL workflows. Retain legacy routing until cutover acceptance. Use isolated fixtures only. See `docs/SPEC.md` for the release contract.

## 1. Reading first

- [x] Store full incoming FLOOR text blocks and MESS message text separately from bounded previews. Tap a row to page through its body and use Quote for reply context.
- [ ] Recover previously truncated cached entries. Verify oversized rich parts, quoted roots, separately fetched thread replies and mixed-script wrapping on both targets.
- [x] Anchor a scrolled timeline on prepend/append, follow the pinned tail and restore the parent position after thread browsing.
- [ ] Test same-count replacements, removals during scrolling and resize during reading.
- [x] Persist timeline event/inset per conversation in shared SQLite. Verify scope checks, cached rooms, draft reload and lost-ack recovery on browser fixtures.
- [ ] Stress large browser caches, quota recovery and reading restoration after deletion or resizing.
- [x] Show initial connection, empty lists, read-only state and failed list refreshes.
- [ ] Distinguish offline, authentication failure, empty transcripts and stale detail data.

- [x] Add FLOOR transcript tier and order controls. Open Stats immediately and handle large responses off the render thread.
- [ ] Verify the FLOOR toolbar and statistics paging on small iOS screens and compare mixed-card transcripts with legacy NOC.

## 2. Trustworthy lists

- [x] Remove the 256-session and 64-request cutoffs; expose oldest-first ordering and MESS unread markers.
- [ ] Profile full projection rebuilds on large databases. The viewport is bounded but session grouping still materializes the projection on the UI thread.
- [x] Reconcile replacement request sets, including removals. Refresh open cancel and wrap eligibility when status changes.
- [x] Disclose grouped subagents and open their transcripts, including children newer than the root.
- [ ] Verify queued-to-running transitions without reopening, sort options, unread filters and receipts against legacy NOC.

## 3. Dependable composition and actions

- [x] Use the same server and target authorization on both platforms. Supply JSON for cancel and wrap-up.
- [x] Add keyboard cursor movement, selection, clipboard commands and Shift+Return. Preserve text when selecting a sticker.
- [ ] Verify native clipboard and Japanese IME confirmation/cancellation. Improve multiline display, touch selection and grapheme editing.
- [ ] Persist sticker and emoji bindings with per-conversation drafts across navigation, backgrounding and failed commits.
- [ ] Verify goals, replies, steering, chat sends, retry and reconnect with fixture writes. Kill/restart mid-send; prove no duplicate operations. Never replay uncertain ad-hoc prompts.

## 4. Acceptance before lifting the freeze

- [ ] Regression tests for every fix. Exercise every visible control against isolated NOC, not just the model.
- [ ] Compare narrow phone, tablet and desktop workflows with legacy NOC. Test iOS VM and WASM independently, including live updates during composition.
- [ ] Exercise long histories, large lists, cold caches, slow connections, disconnects, credential expiry and storage pressure.
- [ ] Verify bounded memory, artwork caches, background replication, old-event invalidation, and scroll/frame latency on supported targets. Do not infer physical-device performance from a VM.
- [ ] Keep host tests and static analysis clean. Record target-specific gaps before release.

Defer mail, new modules, expanded media, additional themes, specialized controls, unrelated replication optimizations and retirement of legacy NOC. Prior engineering backlog is in Git history; release invariants still apply.
