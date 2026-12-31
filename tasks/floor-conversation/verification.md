# FLOOR Conversation — December 31, 2026

## Scope

The shared SDL client uses FLOOR's managed document metadata and the NOC session endpoints. The worker publishes the root statistics snapshot. The UI keeps only event keys and recorded times for the ordered stream; message text and documents are fetched in bounded windows. The UI still rebuilds the key vector on a changed FLOOR generation. This is not a worker-maintained incremental event index.

The host store oracle generates 89 related sessions, including a nested child, and 178 / 609 / 19,704 / 24,933 eligible events. It walks both orders at each tier and checks timestamps and coverage, discarded assignments, return receipts, branch removal and missing tiers. It is independent of the private workload. Separate regressions reject a child cached with mismatched usage/error overrides, schedule its replacement and prevent a detached nested delegate from being woken by its parent's stale links. This is not an exhaustive identity comparison for every possible fork or stale response.

The isolated browser operator case exercises a separate synthetic 89-agent NOC job at 320 × 548: disclosure, Thinking, tool errors, all six rankings, agent 89, reopening root totals and no commands. The other cases cover historical permissions, steering, usage, responses and bulk read. The regular FLOOR scenarios cover the composer, navigation, tier changes, statistics and synthetic writes. The host render loop also checks four widths and both themes. StrictDoc `./check` verifies links only.

## Kuromame

Portrait iPhone5,2, iOS 8.4.1, OpenGL ES 2/VSync, 320 × 548. Disposable offline HELMbench, not the normal app. Three validated 53-action launches per build per variant. Both after summaries were reproduced from the raw logs and shutdown was confirmed. Numbers are app-side intervals, not display scanout. No forced-delay controls are included. The unrelated standard v2 failure (98 instead of 113 actions) remains rejected. The supplemental host v8 run reached the new FLOOR fold, Stats and participant checks. Its full trace failed a BUNK calendar transition check and contained only 102 of 126 required actions. Neither result is accepted performance evidence. No validation thresholds were relaxed.

Local evidence directories under ignored `build/kuromame/`:

| Variant | Before | After |
| --- | --- | --- |
| v3, 160 messages | `20261231T113245Z-jdIQLj` | `20261231T125625Z-zHfDix` |
| v10, 24,933 events | `20261231T115821Z-s8BSaz` | `20261231T124558Z-4owZkX` |

For each row below: median launch p95 / p99, then worst observed gap across all launches, in ms. Distances are median logical pixels. Same journey and device do not imply identical travel: folding and changed geometry alter the viewport.

| Variant and leg | Before | After | Distance before → after |
| --- | --- | --- | --- |
| v3 Chat | 17.060 / 18.435 / 26.223 | 17.258 / 20.310 / 22.104 | 662 → 478 |
| v3 Older | 17.004 / 17.873 / 20.452 | 17.092 / 17.739 / 19.645 | 8,503 → 8,577 |
| v3 Newer | 17.046 / 17.597 / 19.822 | 17.069 / 17.729 / 22.471 | 8,595 → 9,061 |
| v3 Reverse | 17.041 / 17.690 / 19.728 | 17.051 / 17.583 / 20.842 | 8,478 → 8,708 |
| v10 Chat | 17.214 / 18.811 / 28.111 | 17.277 / 18.762 / 21.019 | 618 → 472 |
| v10 Older | 17.056 / 17.703 / 20.073 | 17.124 / 17.888 / 21.974 | 8,736 → 8,741 |
| v10 Newer | 17.049 / 17.357 / 20.431 | 17.092 / 18.123 / 20.376 | 8,628 → 8,606 |
| v10 Reverse | 17.062 / 17.384 / 24.185 | 17.011 / 17.558 / 21.301 | 7,941 → 8,025 |

All eight after p95s exceed 16.67 ms. All p99s are below 33.33 ms. No missing-content frames across nine after deep-chat legs per variant. The median time to ready for opening a goal increased from 36.857 to 41.654 ms on v3 and from 39.409 to 75.914 ms on v10. A rejected intermediate SQL staging-table design took 530.030 ms on v10. Removing the write-heavy staging table recovered most, not all, of that regression. Agents ready changed from 117.078 to 119.099 ms on v3 and 121.202 to 122.451 ms on v10.

### Interpretation and reproduction

The matched v10 renderer control is **pre-merged**, not 89 live downloads. The local extractor uses only relative time, participant number, tier, kind, size and failure. It checks counts, ordering and timestamp ties. The control substitutes synthetic Station text, uses short fixed-size indicators at Activity and Thinking, and replaces the final event with the standard untimed large reader report. This preserves scale but does not reproduce every Markdown wrap, original document size, delivery latency or graph edge. No real session text, profiles or source files belong on the phone. For an authorized local input, run `python3 -B scripts/floor_replay.py "$PRIVATE_PROTOTYPE"` to generate `build/floor-replay.inc` with mode 0600. The ordinary build and tests do not require that file.

Run `HELM_BENCH_REPLAY=1 make -j4 bench-rec` then `HELM_BENCH_REPLAY=1 bash scripts/bench_kuromame.sh 3`. Use `HELM_BENCH_DEEP=1` instead for the independent v3 journey. Compare only like variants with `python3 -B scripts/compare_kuromame.py "$BEFORE" "$AFTER"`.

The v10 capture followed the index optimization. The subsequent v3 run also included a fix for large reports: the compact preview displays an inert leading paragraph and the probe checks the painted heading instead of relying on an intentionally disabled Copy operation. The full reader still checks the end of the report. Later integration fixes (child usage ownership, display labels and filtering) were checked separately; the phone traces are not timings of the final release IPA. They do not measure a live job, command dispatch, roster search, chart sorting, every new gesture or complete native/WASM parity. No running service was restarted.
