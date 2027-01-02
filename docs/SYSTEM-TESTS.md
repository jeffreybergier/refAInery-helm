# HELM system tests — browser first

## Scope and acceptance contract

| Capability | Boundary | Depends on |
|---|---|---|
| synthetic services | real NOC listeners and MESS ledger; throwaway modules, no provider, Pi or live account | sibling NOC and MESS |
| presentation probe | observe labels, controls, bounds, scroll state and actual canvas pixels; no commands or storage access | separate instrumented WASM build |
| browser driver | `pw` on one owned tab; exercise the normal browser → SDL input path | probe, services |
| scenarios | platform-neutral workflow assertions plus browser-specific cases | driver |
| evidence | link scenario IDs to existing requirements and save per-run observations, not just link counts | scenarios, StrictDoc |

Run the harness tests first to check pixel and delivery oracles, then exercise MESS and FLOOR against disposable data. A case passes only if its assertions run. Timeouts, missing evidence, wrong targets and duplicate effects are failures. Missing native verification is not a browser pass. Never accept a result based solely on a mocked server response, an input echo, or an internal store write.

Use a distinct build directory. Do not add a test command API to HELM, change application permissions, modify the browser profile settings, use the deployed NOC or overwrite a user tab. Keep diagnostics local under `build/`. Stable IDs describe scenarios, not steps or implementation files. Requirements may have multiple partial tests; neither a passed scenario nor a source marker closes an entire requirement. The cross-platform gate RF-SYS-HELM-002 needs independent iOS evidence. Real IME candidate placement, clipboard integration, touch ergonomics, physical-device performance and subjective appearance remain manual.

## Run from the HELM checkout

Use the sibling `refAInery-noc`, `refAInery-mess` and `refAInery-spec` checkouts, the project's Node runtime and `~/.local/bin/pw` in a graphical session. Keep Chromium visible and at least 390 × 640 CSS pixels inside the window. The suite opens and closes its own foreground tabs. Do not run other browser suites or interact with the test tabs concurrently.

```sh
node --test source/tests/system/{harness,floor-sample}.test.mjs
podman compose run --rm wasm-preview system-test
node --test source/tests/system/smoke.test.mjs
node --test source/tests/system/floor-operator.test.mjs
node --test source/tests/system/scroll.test.mjs
node source/tests/system/run.mjs --list
node source/tests/system/run.mjs                      # all cases, sequential
node source/tests/system/run.mjs HELM-MESS-017 HELM-FLOOR-004
```

Rebuild after changing C, browser code, `observe.*` or `input.js`. The instrumented `build/wasm-system/` must **never** be staged in `build/noc-helm/`. The normal `wasm-preview` build has neither test hook. The test build uses a per-tab IndexedDB and Web Lock name to isolate reused loopback ports, without requesting persistent storage. It retains the NOC context, shared SQLite code, durability path and authorization checks. Closing the tab ends the session; Chromium may retain synthetic origin data. The fixture closes listeners and removes its temporary server directory. No shared preview, service restart, clipboard mutation, real provider, or agent execution is required.

## Connected list performance

For RF-SWT-HELM-011, the scroll suite drives 86 wheel pulses in each direction on connected fixture lists. It checks movement, rendered rows, scope changes and zero UI SQLite statements from input through presentation. The worker's reads are intentionally excluded. Work time includes SDL submission and label observation; intervals also include WebGL readback, browser scheduling and the test driver. Cache misses count text bakes, not GPU time. Report p95/p99 against the 60 Hz targets, not as a physical device prediction. The iOS benchmark in the README is a separate synthetic timeline and idle regression, not the connected list workload.

Host WAL regressions supplement, not replace, the browser suite. Run
`SDL_VIDEODRIVER=dummy RF_REC_ASYNC_CASE=page build/rec-view-test` for scoped
READY costs/keyset direction and `RF_REC_ASYNC_CASE=moving-ready` (same binary)
for manifest-checked viewport coverage under WAL writes, writer and checkpoint
success with READY paused, and actual presented travel during long wheel
reversals with and without REC publications. The test reports clamps before
and after worker handoff; this is not a frame-interval measurement.
`RF_REC_ASYNC_CASE=fallback` checks paging without a worker, and `deep-probe`
checks that a clamped frame reports its drawn rows but misses intended content.
`RF_REC_ASYNC_CASE=downloaded` checks stale Play membership,
`play-action` checks action freshness, and `cancel` covers playlist cancellation.
`build/rec-view-test --news-scopes` checks exact News counts, menus and ordered
pages against raw committed rows. It also checks SQL work during opens, seeks
and offset jumps as Podcast archives and read articles grow; no renderer is needed.
`SDL_VIDEODRIVER=dummy build/render-loop-test --floor-only` exercises retained
document gestures and a second-connection revocation between preparation and
present, including the outgoing snapshot. Reader jump/layout checks run with
`--reader-only`. None of these commands uses a browser or real service.

## Interactive FLOOR design review

After building `wasm-preview system-test`, run `node source/tests/system/walkthrough.mjs`. Ctrl+C closes the owned tab and disposable listener. This opt-in sample replaces the small FLOOR fixture only for this preview. All content is fictional and the clock is anchored at launch. Try searching for `quota`, switching to Pi or All, or comparing creation order with the last-activity ages. Open the first running goal, use the tier selector to switch Chat to Thinking, and inspect a tool result. Follow a delegation or open a ranked delegate from Stats. Reload the delegate link and check Back restores the lead. Verify that only the lead has Mark as Read and Actions; both views have tier and View. An eligible active agent offers steering rather than a reply. From the lead open Stats, inspect Usage inline and tap the active Agents tab to choose Timeline. The separate `floor-operator.test.mjs` cases exercise URL overrides, retention, read receipts, cancellation and goal-wide Statistics against the disposable NOC. The queued request has no session yet and no creation timestamp, so it sorts last. This is a static list with sample transcripts, not a delivery or live-transition test: FLOOR mutations are rejected.

## What a run proves

| Stable cases | Observations | StrictDoc test pair suffix |
|---|---|---|
| MESS 001–010 | Browser native edits, Return and send shortcuts, synthetic composition, selection, drafts, overflow, byte limit | 001 |
| MESS 011–019 | Accepted, ordered, rejected, retried, disconnected, lost ACK, interrupted and echoed sends | 002 |
| MESS 020 | Read-only chat | 003 |
| MESS 021–023 | Color emoji, density and received artwork pixels | 004 |
| MESS 024–028 | Pack import, exact outgoing artwork, reload, unselected prefetch and offline picker | 005 |
| MESS 030–040 | Service filter, history anchors, arrivals, quote and thread, reactions, oversized body, image viewer, refusal and wheel indicator | 006 |
| MESS 041–043, FLOOR 008–009 | Copyable ASCII links, exact cold event, thread reply, scoped email, managed job transition, run and transcript selection, Back/Forward and unavailable targets | System 008; shared codec and HTTPS probe: software 009 |
| FLOOR 001–007 | Scope, sort, unread, find, compact controls, tier request, order toggle, statistics, synthetic managed reply and inline goal draft recovery and submission | 007 |

`source/tests/system/scenarios.mjs` marks the corresponding `RF-SYST-HELM-*` and `RF-SWT-HELM-*` ranges in `refAInery-spec/requirements/helm-verification.sdoc`. Each case names its narrower requirement subset. The runner rejects missing requirement IDs and invalid selections. StrictDoc `./check` resolves the source links independently and does not execute tests. Case 029 is intentionally unassigned: cache clear and unowned pin classification are host tests, not browser workflows. Run `make -j4 test analyze` **before** `bash scripts/test_noc_fixture.sh` to refresh those binaries.

Each case has a new loopback fixture and a fresh tab. The driver selects rendered text or control bounds and checks that `pw` produced a trusted canvas click there. Only geometry, synthetic wheel and synthetic composition use the test page's temporary `step` fragment adapter, which restores the prior address before the next click. Link cases exercise real fragments, browser traversal and a separate test tab with an empty replica. The normal build retains its one-writer lock; `source/tests/browser-mess.test.mjs` also reopens the copied room URL in a new document on both listener types. No adapter calls an application command. Real key input and native field filling use `pw`. The probe records SDL draw submissions, not proof that each label is unobscured. PNGs are actual SDL canvas frames, not OS screenshots: the separate native textarea's value, selection and geometry are in the matching JSON, not the PNG. Pixel assertions cover selected regions, not general visual quality. A reload interrupts the page, not the machine. The delayed ACK case holds the HTTP reply past the real timeout after the synthetic provider effect and requires a lookup of that same operation. This is not an exactly-once guarantee for arbitrary providers or FLOOR prompts.

`build/system-tests/<timestamp>/report.html` links to paired PNG/JSON frames and client and server event logs. `results.json`, `environment.json` and `junit.xml` record case status, timings, build hashes, browser, repository heads and dirty flags. The runner exits nonzero on failure, saves failure observations when possible, and marks unfinished cases not-run. A filtered run reports only selected cases. Inspect the recorded heads and hashes before comparing runs. Artifacts stay local. For another platform implement the presentation, input, capture and fixture boundary used by the cases; browser-specific keys, composition, reload and pixels require independent native equivalents.
