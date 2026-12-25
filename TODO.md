# HELM full replication and offline media

**Priority: keep retro devices responsive during sync.** Selection changes the order of work, never which authorized records are replicated. Keep network, decoding, cache maintenance and synchronization writes off the render thread. Bound work by bytes and time as well as rows. Don't trade responsiveness for faster backfill.

Update this checklist with each change. Check items only after verification; record the command, target and results below. A host pass does not count as an iOS pass.

## 1. Contract and baseline

- [x] Agree on scope and dependency order: MESS and FLOOR, including child transcripts, on native and WASM.
- [x] Trace the selection gate (`source/shared/main.c`, `source/native/noc_worker.c`) and eight-page fetch limit (`source/native/noc_sync.c`).
- [x] Record the existing host benchmark before changing behavior.
- [ ] Reconcile `../refAInery-spec/requirements/helm-software.sdoc` (open-only child fetch), NOC RF-SW-NOC-010 and `docs/SPEC.md`. Preserve authorization, branch and visibility restrictions.
- [x] Run the seeded journey in the disposable iPhone 5 iOS 6.0 VM; reproduce and fix the rejected tall-screen window query.
- [ ] Repeat VM workloads and investigate navigation spikes before tuning rendering budgets.

## 2. Replication foundations (independent)

### `noc-replication`

- [ ] Verify provider support for durable changes, removals, owned pack inventory and stable asset revisions. Report partial coverage explicitly.
- [ ] Supply bounded snapshot pages and ordered replay from a common checkpoint for MESS and FLOOR. Preserve existing clients. Avoid polling every thread on every cycle.
- [ ] Test concurrent snapshot changes, duplicate delivery, interrupted pages, expired cursors, restart, denied access and account isolation.

### `client-replica`

- [ ] Migrate SQLite without losing drafts, outbox, preferences or reading positions. Keep authorized structured data outside all LRU budgets.
- [ ] Store complete MESS histories, participants, edits, reactions, replies, receipts and asset references; FLOOR sessions, child transcripts, goals, requests, results and statistics.
- [ ] Commit each change with its cursor; persist per-history backfill progress. Stage resets before replacing readable data. Pause on disk full without skipping changes.
- [ ] Verify bounded indexed queries on large histories and short write transactions. Never hold a write lock across network or decode work.

## 3. `client-sync` — depends on both foundations

- [ ] Open locally first. Subscribe from the snapshot checkpoint while backfilling. Resume on relaunch, reconnect and foregrounding.
- [ ] Prioritize revocations/outbox, live changes, visible gaps, recent history, older history, then enrichment. Bound queues, coalesce duplicates and guarantee background progress.
- [ ] Remove selection as a fetch requirement. Update only affected windows; off-screen commits must not trigger unnecessary queries, text bakes or frames.
- [ ] Verify offline reading and local drafts, safe replay of supported sends, and accurate incomplete/offline status.

## 4. `client-assets` — depends on `client-replica`

- [ ] Download complete purchased and deliberately acquired free packs automatically, including animated originals. Repair missing/corrupt files. Never evict owned assets on LRU, low space or media clear.
- [ ] Prefetch received unowned stickers under the normal visual LRU alongside avatars, thumbnails, posters, emoji and previews. Fetch unowned catalog previews on demand.
- [ ] Deduplicate within authorization scope. Promote existing bytes when a pack becomes owned. Purge revoked data without deleting still-authorized references.
- [ ] Lazy disk limits: 512 MiB visual assets and 2 GiB originals (64-bit accounting). Evict least recently used to 90% on overflow. Protect free space and handle browser quotas.
- [ ] Load originals on demand except small voice messages. Test cache clear, restart, eviction, low space and offline hits without network access.

## 5. `client-render-cache` — depends on `client-assets`

- [ ] Bound decode buffers, SDL textures and rendered text by bytes. Limit source dimensions before allocation; prioritize visible rows and adapt prefetch to memory pressure.
- [ ] Release replaceable RAM resources under pressure. Recover from disk without re-downloading. Preserve separate picker and conversation caches.
- [ ] Test decode/texture/text profiles in MiB: 2/4/2, **4/8/4** (initial), 4/16/8 and 8/24/8. Measure total process memory separately. Choose limits from results.

## 6. `client-sync-verification` — depends on all modules

Use isolated synthetic data only. No production writes or real conversations.

- [ ] Start empty, never open a thread, complete synchronization, disconnect NOC and browse previously unopened MESS histories, FLOOR parent/child transcripts and all owned packs.
- [ ] Make remote changes while disconnected. Reconnect, verify edits, deletions, new data and revocations with no gaps or duplicates. Kill and resume mid-backfill.
- [ ] Stress rapid scrolling, sticker-heavy rooms, large photos, pack browsing, repeated navigation, long transcripts and concurrent backfill. Verify settled idle draws remain zero.
- [ ] Record p50/p95/p99 frame CPU, present intervals, input latency and window reads; peak/settled RAM, cache hit rates, decodes, evictions, requests and bytes. Investigate stalls against the 16.7 ms frame target, not just averages.
- [ ] Run `make -j4 test analyze`, `make bench`, NOC `npm test`, umbrella `scripts/test-all.mjs --with-spec`, connected WASM and iOS 6 VM fixtures. Investigate skips. Confirm physical-device performance separately before claiming 60 Hz.

## Evidence

- `make -j4 test analyze` and `make bench` passed with the tall-screen regression test. The previous 96-row buffer allowed reads exceeding `RF_PAGE_MAX` (64). Windows now trim overscan to fit and use 64 slots per pane.
- Disposable headless iPhone 5 (N42, iOS 6.0 10A405), `HELM_BENCHMARK=1 ios-preview`, no profile, fresh NAND each run. Before the fix the journey failed to enter detail (98 window queries). After: home → MESS → detail → MESS, 3 window queries, 40 text bakes, 154 frames, 0 idle draws. One successful run, not a connected-sync test or a 60 Hz pass. Steps 70/108 took 177/172 ms CPU opening list/detail.

| VM metric (ms) | p50 | p95 | p99 |
|---|---:|---:|---:|
| Frame CPU | 3.70 | 11.06 | 171.50 |
| Present interval | 19.10 | 24.51 | 44.95 |
| Input to present | 7.01 | 32.14 | 179.56 |
| Window fetch (3 samples) | 3.03 | 7.53 | 7.53 |

- Host baseline at `3b5c0ee`: `make bench` passed (SDL dummy, seeded 12,000-row MESS journey, no connected sync). 203 frames, 3 window queries, 32 text bakes, **0 idle draws**. One run; not a device budget.

| Metric (ms) | p50 | p95 | p99 |
|---|---:|---:|---:|
| Frame CPU | 0.06 | 0.25 | 4.95 |
| Present interval | 16.67 | 16.85 | 31.73 |
| Input to present | 2.56 | 16.72 | 16.85 |
| Window fetch (only 3 samples) | 0.08 | 0.82 | 0.82 |
