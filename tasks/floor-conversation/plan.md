# Implementation Plan: FLOOR Conversation and Statistics

Source: [approved capability map](../../spec/capability-map.md), [operator contract](../../spec/SPEC-floor-operator.md), StrictDoc `refAInery-spec` at `3e3d42b`. The map links all four module contracts. The scope is managed job detail and Stats, not the Goals list or a second client. This is an implementation proposal, not a record of completed functionality.

## Delivery Order and Checkpoints

| Sequence | User-visible result | Depends on | Evidence required to advance |
|---|---|---|---|
| Baseline | Reproducible, private-data-free replay on the existing client | Approved workload | Host workload audit and three matched Kuromame launches on supported paths; record unsupported cases as gaps |
| [floor-session](../../spec/SPEC-floor-session.md) | Switch between All Agents, lead and delegates, including cold history | Typed FLOOR events and branch membership | Compare ordered identities for every tier and scope, pending and stale cases, isolated command targets |
| [floor-conversation](../../spec/SPEC-floor-conversation.md) | Recognize speakers and read their complete work | Session selection and document ownership | Rendered frames, reader round trips, keyboard and draft tests on compact and adjacent panes |
| [floor-timeline](../../spec/SPEC-floor-timeline.md) | Fold, scrub and resume reading without jumps | Same ordered event index and measured viewport | Endpoint, direction, anchor, missed-frame and input tests on host, WASM and phone |
| [floor-statistics](../../spec/SPEC-floor-statistics.md) | Inspect job totals and return directly to an agent | Root rollup, participant navigation and timeline entry point | Independent total and coverage checks, all orders, last-agent navigation, unchanged operator paths |
| Release verification | Equivalent behavior on iOS and WASM | All four modules | Full suites, StrictDoc source traces, frame review and matched phone measurements |

The approved checklist location is `tasks/floor-conversation/todo.md`. Existing `tasks/plan.md` and `tasks/todo.md` belong to another project. Changes to shared state, database migrations and pane ownership must be sequential. Fixture design and additive producer statistics can proceed independently of visual work once identities are defined. Serialize real phone runs and graphical browser suites. Keep any concurrent work in separate worktrees.

## Baseline and Workload Fidelity

Pre-change checks on 2026-12-31: HELM `007ca18`, FLOOR `7f7c5ac`, NOC `9862caa`. Both WASM builds and the iOS build succeeded. The normal IPA contains ARMv7 and ARM64 slices. The instrumented and normal WASM builds use distinct storage namespaces. These checks do not establish iOS interaction parity.

| Existing behavior checked | Result |
|---|---|
| FLOOR `npm run check`; `node --test tests/session-*.test.mjs tests/{pi-session-index,openrouter-baseline}.test.mjs` | Type check passed; 60 tests passed |
| NOC `node --test tests/{floor-hub,session-feed,session-operations}.test.mjs` | 38 tests passed |
| HELM `node source/tests/system/run.mjs HELM-FLOOR-{001..009}` | 9 isolated browser scenarios passed |
| HELM `node --test source/tests/system/floor-operator.test.mjs` | 2 operator tests passed |
| HELM `node --test source/tests/system/scroll.test.mjs` | 5 list tests passed; FLOOR list 172 frames, zero UI SQL, p95 interval 17.10 ms. This is a list measurement, not chat. |

Local pre-change logs: `build/floor-before.zkNJKy/`; browser report: `build/system-tests/2026-12-31T11-46-00.573Z/report.html`. These results do not cover the new workflows.

Preserve the existing deep v3 test as a smaller regression control. Its 160 messages are not representative of the large job. Do not lower the standard v2 validator's 113-action requirement to accept the unrelated 98-action capture. Keep any repair to that journey separate.

Before changing application behavior, use a distinct, versioned opt-in FLOOR workload in the existing offline HELMbench runner (`source/tests/rec_benchmark.h`, `scripts/build_ios_preview.py`, `scripts/bench_kuromame.sh`, `scripts/rec_benchmark.py`). The baseline build may contain test instrumentation only. Seed through normal test store/projection boundaries, never by injecting rendered rows or opening a live NOC connection. Check the benchmark bundle identifier, variant, fixture signature, geometry, device, positive stalls, actual selected identities, movement, content and shutdown. No change to the installed normal client.

Generate the local fixture from an allowlist of numeric and enumerated fields. Rebase times, remap identities, and synthesize replacement documents preserving length, paragraph structure, wrapping and long-reader stress. Do not copy arbitrary strings, URLs, absolute dates, markup payloads, transcripts, commands, prices tied to identities or private reasoning into a build. Reject the fixture on any unexpected content. Keep all generated inputs, reports and captures under ignored `build/`; use fictional deterministic data for committed tests. Verify 89 participants, 88 assignments, 178 / 609 / 19,704 / 24,933 cumulative events, including 12,183 equal-time adjacencies. Distinguish replay counts from arbitrary production recordings: server overrides, additional event types or unavailable records can legitimately change counts.

Use identical common actions and fixture for before/after timings, with a separate extension for new-only paths. When the original cannot render all members, record that limitation; never compare a partial history with the full replacement as equivalent work. Do not include fixture import, synthetic stalls or idle windows in scrolling percentiles. Measure cold opening separately. Use the same measurement overhead and three launches per matched sample.

## 1. Select and Synchronize a Job

**Preserve identity before filtering.** `session-transcript.ts` currently obtains an agent ID in `returnedAgents` but `childReports` discards it. `noc_sync.c` constructs `line:ordinal` after filtering, so an extra part on the same line can shift identity. Add stable source record/part references, typed role and recipient plus validated assignment/return linkage in FLOOR's existing projection. Derive role from saved fields, not translated titles. Keep a separate original document locator and source tier. Preserve existing card shapes and NOC grants; test relaying through `floor.sessionOperation` before considering any NOC code change. No new route or direct module access.

`pi-session-index.ts` already checks saved branch receipts and marker identity. Preserve those checks for nested agents and branch changes. Join receipts only when the source establishes a unique link; do not use equal timestamps, matching prose or participant alone to deduplicate multiple reports. Keep the original report in All Agents, the delivered representation at receipt time in lead history, and a clearly identified receipt fallback if the original is unavailable. Never invent a child identity from an old unlinked record.

**Keep reading state separate from permissions.** Resolve a stable root and a separate participant selection in `session_model.c` and `participants.h`. Never use display order, a badge or a filtered search result as a write address. Keep action capability, exact recipient, draft and pending operation in their current authorization path. Opening a participant or Stats does not submit, move draft text, mark the entire tree read or authorize a root action. Preserve historical read-only behavior and explicit direct links. A missing member yields an unavailable selection, not a silent redirect to the lead.

**Keep pages coherent.** `history_view` owns per-session cursor, offset and tier; current grouped SQL and `backfill_turn` limit merging and notification to tiers 3–4. Extend the existing bounded worker queue to reconcile a desired group scope against per-member committed coverage at every tier. Include job, membership revision, session, branch, tier and overrides in the work identity. Do not propagate a root's numeric branch tip into a child. Separate the participant's saved standalone branch from job membership. Deduplicate work, prioritize visible gaps, retain fairness for other histories and avoid refetching unchanged children. Reject late work before publication. Commit page contents, document references and continuation atomically. Keep prior committed data on transient failure, marked as such; revoke inaccessible rows and actions on authorization loss.

**Index the selected history.** Replace repeated full-history count, window-function position and deep OFFSET sorting in `group_history.h` with a rebuildable, indexed projection of lightweight keys in the local store. Reuse existing payload and document storage. Keep one canonical order for counts, time seeks, anchor lookup, window reads and reverse traversal; preserve recorded group/part semantics. Resolve ties with stable source keys, not render positions. Unknown dates remain visible but outside dated bins. Advance adjacent windows by key, fetch bounded previews only after selecting keys, and publish results for the active generation only. Rebuild incompatible derived caches without resetting existing outboxes, drafts, credentials or reading state. Validate migration and interruption on a populated database.

**Check:** RF-SWT-HELM-012. Exercise cold and warm membership, branch forks, repeated line numbers across sessions, delayed and coalesced returns, nested agents, rapid tier changes, reset, missing/removed members, denial and recovery. Compare concatenated pages in both directions against an independent expected identity sequence. Preserve current reply, steering, cancellation, wrap-up and retry behavior with synthetic destinations.

## 2. Read and Operate the Conversation

Keep `main.c` as the existing pane and input integration point. Use shared `controls.h`, `roster.h`, `chat.h`, `floor_panel.h` and theme roles for the selected job. Reuse measured row windows and the existing inert reader. One geometry calculation must drive drawing, clipping, accessibility labels and hit testing. Inactive or clipped controls cannot receive input. Keep ordinary Pi and MESS paths distinct.

Default a fresh managed detail to All Agents and Chat. Explicit navigation or restoration wins. Pin All Agents and the lead, filter delegates by number, name or assignment and retain selection when changing tier. Use typed authorship for bubble side, numbered agent badge and YOU/HRN; preserve report authorship, budget recipients and failures. Apply Title Case only to UI and displayed assignment titles. Never change stored, copied or sent content. Thinking must expose only time and size, including in previews, readers, search and accessibility labels. Do not persist new private thinking body content in the managed projection. Old caches must not bypass that policy.

**Check:** RF-SWT-HELM-012 and RF-SYST-HELM-009. Compare actual rendered frames, clipped hit regions and reader return on 320 × 548 and 360, 375 and 440 pixel panes, both themes. Include mixed scripts, long assignments, tables, resizes, stale gestures, a multiline draft and changed permissions while a confirmation is visible. Check source card links and Back from a peer pane. Test all operations only against isolated NOC.

## 3. Fold and Seek Without Losing Position

Derive the 80-bin histogram from the same committed eligible key set, not job-wide statistics. Cache it by generation; recompute outside drawing when bounds or filters change. Preserve zero bins and handle zero/one dated event. For each pointer move coalesce to the newest target; map time to an indexed key, clamp endpoints and discard obsolete responses. Preserve chronological chart orientation even in reverse order. Stop momentum when starting a scrub. The last pointer position must win.

Retain explicit user-scroll direction and accumulated motion independently of automatic layout corrections. Fold the masthead before the options, using the approved 14-pixel dead zone, reveal on reverse, and retain disclosure and Stats. Respect reduced motion and prevent gestures from hitting both chart and controls. Before changing viewport height or installing a different window, capture the visible source key and pixel offset. Restore it, or the nearest eligible timestamp if filtered out; preserve live following only at the live edge. Avoid the current unconditional tier-change reset after `refresh_detail_at` in `main.c`. Bound overscan, text measurement, texture residency and pending work; no per-frame JSON, storage aggregation or offscreen transcript traversal.

**Check:** RF-SWT-HELM-013. Measure SQL work and VM steps, layout counts, texture misses, peak memory, dropped or stale content and tap-to-ready separately from present gaps. Under concurrent unrelated WAL changes and actual selected-job updates, seek both endpoints and across empty intervals, reverse near edges, resize, switch tiers and re-open Stats. Compare equivalent windows on increasing history sizes.

## 4. Inspect Statistics and Return to Chat

**Producer:** `session-statistics.ts` currently counts errors in activity, but `byTool` has calls only. Count distinct failed result records by recorded name, including undated and unattributed events, independently of requested calls. Merge the union of names and retain true zeros. In `pi-session-index.ts` reuse the marker-verified summaries already loaded for `rollup.agents` to supply start, elapsed span, responses, calls and errors for lead and members. Preserve missing values, per-field coverage, existing prices and single-session fields. No extra child requests. Do not reprice locally or derive duration by summing overlapping spans.

**Client:** Resolve Stats by root key for a managed job, not `detail->thread` when viewing a child. Preserve the specific source key for authorized response pages. Use the existing worker to validate and project structured totals and versioned rows. Replace the fixed `RF_AGENTS`, `RF_SPANS` and `RF_BREAKDOWN` arrays rather than enlarging the per-pane and worker-report copies. Publish a compact revision and bounded pages of rows, with checked sizes, generation ownership and explicit unavailable/partial states. Reject old responses after navigation; keep the last valid same-job snapshot labelled stale on transient failure. Sort once per change, not while drawing. Use 64-bit counters, tested above 32-bit limits, and track presence independently of value.

**UI:** Use the existing pane presentation and dismissal path. Overview inspects intervals and delegation occupancy with coverage and baseline caveats. Usage preserves reasoning within output, model expansion and response inspection. Tools keeps just counts, totals and two orders. Agents uses six deterministic orders and joins by stable participant identity. Resolve row identity again at activation, close the modal and select the member through the normal conversation path without changing tier. Ordinary dismissal instead restores the previous focus, anchor, draft and fold state. Remove the previous scope selector, not the underlying ordinary Pi statistics capability.

**Check:** RF-SWT-FLOOR-184 and RF-SWT-HELM-014. Reconcile fixture sums, unknown data and pricing coverage at every level. Test more than 48 breakdown rows, 32 agents and 32 spans, ties, large counters, stale/legacy payloads, missing transcripts, unavailable prices and excluded records. Verify last-row selection at Chat and Thinking and reopening the same job totals from a child. Count requests to detect per-agent fan-out.

## Verification and Release

Start each behavior change with a failing focused regression, then verify the smallest complete path before expanding. Reuse the commands in the [capability map](../../spec/capability-map.md) and [phone contract](../../spec/SPEC-floor-timeline.md). Run the isolated browser suites serially. A build or a passing browser suite cannot stand in for an iOS interaction. Retain per-target evidence and label any unsupported route. Keep test-only media, instrumentation, sample histories and user data out of normal artifacts.

For producer and integration changes, from the umbrella:

```sh
(cd refAInery-floor && npm run check && npm test && npm run test:host)
(cd refAInery-noc && npm test)
scripts/test-all.mjs --with-spec --with-host
make -C refAInery-helm -j4 test analyze
(cd refAInery-spec && ./check)
```

Register any new traced tests in `refAInery-spec/components.json`; link actual implementation and test ranges, not whole files or planned checks. Verify all new requirements in `out/coverage.json`. Review cross-repository compatibility, native ownership and migration failure paths before publishing. Keep previous clients usable while the additive producer rolls out. Do not restart a service or interrupt jobs as part of verification.

On Kuromame report individual launches, median p95 and p99, worst gap, stalls, readiness, content misses and overhead separately. Targets are 16.67 ms and 33.33 ms; flag reproducible matched regressions and absolute misses independently. Require zero missing prepared content. Do not claim parity until the corresponding native and browser journeys both pass.
