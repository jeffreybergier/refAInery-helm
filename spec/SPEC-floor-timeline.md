# floor-timeline — Navigate Long Conversations

Keep the selected history navigable with one hand while maximizing reading space. Use [session identities](SPEC-floor-session.md) and the [conversation viewport](SPEC-floor-conversation.md), not the job-wide Stats buckets. RF-SW-HELM-023 and the [common contract](capability-map.md) apply.

## Interaction

- Show the current participant and tier, time range with zone, and a histogram of eligible events across the selection, including quiet intervals. Use the reference's 80 bins and square-root height scale. Highlight the reading position. Counts include each dated eligible event exactly once, not just mounted rows. Mark incomplete coverage. Preserve untimed events without inventing times. Empty, single-time and equal-time ranges must be safe.
- Leave only the interactive timeline and Stats below navigation on the lead. Center the borderless Stats disclosure and right chevron beside the timeline with a vertical divider. Delegates have a full-width timeline and no divider or Stats action. Keep identical Y positions, heights and label and chart baselines across roles. Neither toolbar folds or changes position in response to scrolling. Keep the bottom toolbar available without a composer.
- Tap or drag to seek by time, including across unloaded windows. Coalesce motion and honor the final position. In ascending order choose the first eligible event at or after the requested time, clamped at both ends; preserve chronological chart orientation in reverse order. Do not steal Stats taps or accept a stale seek after selection changes. Make equivalent operation possible without dragging.
- Preserve visible event identity and pixel offset when heights settle, pages arrive, a reader closes or data changes. When a row disappears use the nearest eligible time. Preserve following at the live edge only while following is enabled. Keep a bounded measured window and overscan. Correctness must not require all rows to be materialized or measured. Distinguish loading from a blank frame or a false end of history.

## Performance Acceptance

Apply RF-SWT-HELM-013 to `source/shared/` viewport, render loop, gestures and `source/tests/` host and phone journeys. Compare work on equivalent windows as history size increases. Count SQL statements and VM work, JSON parsing, measured rows, texture misses, memory high-water, update/draw/present time, tap-to-ready, missing frames and idle work. No per-frame aggregation, parsing or transcript-length layout. No stale content, blank prepared-window transitions, misdirected taps or unbounded growth on repeated traversal. Keep host and phone results separate.

Use [Kuromame controls](../docs/kuromame.md) on the physical iPhone 5 in portrait. From HELM:

```sh
make -j4 build/render-loop-test
SDL_VIDEODRIVER=dummy build/render-loop-test --floor-churn-profile
HELM_BENCH_DEEP=1 make -j4 bench-rec
HELM_BENCH_DEEP=1 bash scripts/bench_kuromame.sh 3
python3 -B scripts/compare_kuromame.py "$BEFORE" "$AFTER" > build/floor-comparison.tsv
```

For the separate large-job journey use a local anonymized replay derived from the approved sample. Preserve event order, relative timing including ties, agent relationships, content length and wrapping distribution, usage and error patterns. Replace text, identifiers, paths and absolute dates. Validate counts against the local source before timing. Require 89 participants, 88 delegations and cumulative row counts 178 / 609 / 19,704 / 24,933 for that replay. Keep the private source and generated replay out of Git. Never install the private snapshot or use a production profile. Use the separate offline HELMbench identity only.

Exercise cold and warm opening, rapid two-way scroll through window boundaries, tier and agent switching, scrubbing, fixed toolbar placement, long reports, Stats inspection, sorting and return to chat. Check actual presented event identities and movement, not just frame counts. Collect at least three valid launches on each comparable build with the same fixture, renderer, viewport, actions and delay controls. Report new-only interactions separately. Do not substitute a smaller fixture or a different journey for a large-job comparison.

Target 60 Hz: continuous-scroll inter-present p95 ≤ 16.67 ms and p99 ≤ 33.33 ms. Report per-launch values, median of launch percentiles, worst gap and misses separately. Investigate any increase in matched median p95, p99 or action-ready time; repeat and explain any reproducible regression before accepting it. A relative improvement does not waive an absolute miss. Exclude deliberate stalls from performance totals; require that the controls detect them.

## Existing Client Baseline, Not Large-Job Evidence

On 2026-12-31, HELM `5047b24`, Kuromame iOS 8.4.1, OpenGL ES 2 with VSync, 320 × 548: three matching deep v3 launches, 53 actions each. The existing fixture has 160 chat messages. Times are milliseconds; percentiles are medians across launches, maximum is the worst observed gap.

| Action | p95 | p99 | Maximum |
|---|---:|---:|---:|
| Chat scroll | 17.06 | 18.44 | 26.22 |
| Older | 17.00 | 17.87 | 20.45 |
| Newer | 17.05 | 17.60 | 19.82 |
| Reverse | 17.04 | 17.69 | 19.73 |

No missing-content frames in the nine deep chat legs. All four median p95s miss the one-beat target. Median ready times were 36.86 ms for the goal and 117.08 ms for Agents. Local evidence: `build/kuromame/20261231T113245Z-jdIQLj/`. The separate standard v2 capture was rejected (98 actions versus 113 required); never use it as a baseline or weaken validation to accept it. The large-job comparison is still outstanding.
