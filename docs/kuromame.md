# HELM native interaction benchmark

Use **kuromame** (physical iPhone 5, iPhone5,2, iOS 8.4.1) for phone timing. Never substitute gomadango. Leave the phone in portrait and don't touch it during the run. The runner uses its configured SSH alias, checks the host key, hostname and model, and uses `appinst`, Activator and `uiopen`. It can dismiss the ordinary lock screen; if a passcode is needed, unlock it yourself.

From `refAInery-helm` with the normal iOS build prerequisites and submodules:

```sh
make bench-rec                          # quick host journey check, not phone data
bash scripts/bench_kuromame.sh 3         # build, install, three launches
bash scripts/bench_kuromame.sh --reuse 3 # rerun an unchanged IPA only
```

The default command runs `podman compose run --rm -e HELM_BENCHMARK=rec ios-preview`. It installs **only** `build/ios-bench/HELMbench.ipa` (`test.refainery.helmbench`), with its own sandbox and URL scheme. The normal client and its profile are not used. A host-side `flock` serializes access across worktrees (a second runner refuses to start). The runner stops only HELMbench between launches and verifies it exited; if SDL swallows SIGTERM the runner force-stops this disposable app. No NOC, Keychain, network worker, media downloads or personal data. No production frame-rate or logging change.

Each invocation prints a new `build/kuromame/<run>/` directory. Keep `target.txt` (device, checkout status and IPA hash), `run-*.log` (raw samples), and `summary.json` together. `--reuse` records the **current checkout**, not necessarily the source of the cached binary; match the IPA hash. A missing fresh trace, wrong route, empty fixture, stationary scroll, lost foreground, buffer overflow or failed delay control invalidates a run. An organically slow action is a measurement, not a runner error.

```sh
# Set BEFORE and AFTER to the two printed evidence directories.
python3 scripts/rec_benchmark.py "$BEFORE"/run-*.log "$AFTER"/run-*.log
python3 scripts/rec_benchmark.py --json "$BEFORE"/run-1.log
python3 -B source/tests/test_rec_benchmark.py
```

## What runs

The test seeds HELM's local REC tables with 64 shows, 6,144 unread episodes and synthetic notes. On iOS it uses the on-disk database and normal list prefetcher. The host smoke test uses SDL dummy video and in-memory SQLite. Neither measures network load. The first open is process-cold, **not** a cold filesystem cache: the seed runs on every launch.

After the home animation, the driver sends pointer down/up through the normal shared touch router: REC → Podcasts → Up Next → episode notes → back. It drags the list over 400 ms, follows momentum, repeats with an intentional stall, returns to REC and opens Podcasts again with warm UI caches. Back is repeated with an intentional stall. Each step checks the destination and relevant contents. The driver coalesces late drag moves; it does not replay missed inputs faster to catch up.

Two **positive controls**, excluded from performance comparisons:

- `control-scroll`: block the UI thread for 100 ms during the second drag. The trace must include a corresponding gap. Look at **max**, not only p99: a single missed beat can fall beyond p99.
- `control-back`: block for 220 ms after the Back action starts, longer than the 167 ms slide. The summary must show a delayed response and zero intermediate phases. Compare with `back-to-rec`.

## Reading a trace

`SDL_GetPerformanceCounter` timestamps the real main loop. Frames are buffered in memory and exported **after** the journey. The header reports the renderer, SDL's VSync *flag*, logical size, fixture count and measured mean clock-read cost. The iPhone GLES2 renderer can report `vsync=False` despite HELM requesting VSync. Keep the normal scheduler: forcing continuous redraw would turn clean idle periods into artificial work and potentially mask the problem. The 60 Hz target is a **budget**, not a claim of physical scanout. `SDL_RenderPresent` return is the submission boundary, not a camera measurement. Scripted input excludes digitizer and OS delivery time.

- **first / first motion / end** (ms): tap release to first present, first presented slide phase different from the start, and settled destination. For a skipped slide the first changed phase is already the endpoint. Count distinct intermediate phases, excluding both endpoints; `0/9 SKIPPED` catches a main-thread stall even if the next two presents are close together. A drag starts at pointer down and ends with the end of momentum; travel is the range of logical list positions.
- **gap**: nearest-rank p50/p95/p99 and maximum between consecutive presents *within one action*. No press hold, inter-action pause or idle time. No interval exists for a one-frame transition. `over_budget` counts strict gaps over 1000/60 ms, including small scheduling jitter. `estimated_misses` sums `max(0, round(gap / budget) - 1)`; neither measures dropped hardware frames. Check first-response time separately. RF-SW-HELM-020 scroll targets: p95 ≤16.67 ms and p99 ≤33.33 ms.
- **update / draw / present**: wall time before draw (including dispatch, effects and preparation), inside draw, and in `SDL_RenderPresent` for rendered iterations. These are separate distributions, not additive percentiles. Gaps also include waits. SQL counts UI connection statements, not worker queries or SQL duration. Bakes count text cache misses. The trace callback, clock reads and sample copies have nonzero overhead; the clock figure is not a correction for the whole probe. Existing application logging stays enabled.
- Raw `perf: frame` fields: elapsed, update, draw and present in counter ticks (frequency in `perf: begin`), slide phases remaining, list position, UI SQL statements since the previous sample and text bakes. No labels or SQL text are exported from the phone.

## Reference run before optimization

Three launches of this harness on kuromame with HELM based on `390bae8` (OpenGL ES 2, 320×548 logical viewport, SDL did not report VSync, clock reads 341–419 ns):

| Tap | Median to first present | Intermediate slide phases per run |
| --- | ---: | ---: |
| REC → Podcasts | 279 ms | 0/9 |
| Podcasts → Up Next | 243 ms | 0/9 |
| Up Next → notes | 57 ms | 7/9 |
| Reopen Podcasts | 259 ms | 0/9 |

On the first Podcasts tap, 258–260 ms went into the UI iteration **before drawing**. The two presents were only 14–15 ms apart. Warm opens still spent 257–258 ms before drawing despite zero text bakes. Investigate synchronous model preparation first; the statement count alone does not attribute that time to SQL.

Ordinary scroll p95 was 17.5–20.8 ms, with a worst gap of 32.5 ms. Injecting 100 ms produced 106–119 ms gaps. Unmodified Back to REC showed 8–9 of 9 intermediate phases; injecting 220 ms produced none in all three runs. These are comparison points, not hard-coded pass thresholds.

## Extending the screen sweep in FLOOR

1. Work in `source/tests/rec_benchmark.h`. Extend `bench_seed` with deterministic synthetic rows matching the relevant committed schema. Keep fixture size constant across before/after. Do not enable real profiles or write to live services.
2. Add named steps to `journey`: a zero-based visible row, `BENCH_BACK`, `BENCH_ROOM` (currently REC), or `BENCH_DRAG`. For other rooms generalize the room index and add an explicit destination/content check in `bench_destination`. Add a dedicated completion rule for non-slide UI such as sheets. Keep unique labels for repeats. Do not call destination setup directly, substitute screenshots for checks, or remove the positive controls.
3. Run `make bench-rec` before using the phone. Split long sweeps into short journeys (2,048 buffered frames, 10 s per action, bounded device wait). Coordinate exclusive access to the phone. The original `make bench` remains the separate MESS/idle test.
4. Build and run at least three phone launches per revision. Compare like-for-like action medians, worst gaps, skipped phases and individual outliers. Separate warm opens, exclude `control-` rows (`control_ms != 0`), and verify the screen still renders real content. Rebuild after every code change. Keep raw evidence under `build/`, not in Git. Report untested paths separately; synthetic offline timing does not prove performance during sync.
