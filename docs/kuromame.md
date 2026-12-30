# HELM native interaction benchmark

Use **kuromame** (physical iPhone 5, iPhone5,2, iOS 8.4.1) for phone timing. Never substitute gomadango. Leave the phone in portrait and don't touch it during the run. The runner uses its configured SSH alias, checks the host key, hostname and model, and uses `appinst`, Activator and `uiopen`. It can dismiss the ordinary lock screen; if a passcode is needed, unlock it yourself. HELMbench keeps the screen awake during its journey without changing the system auto-lock setting. It allows startup lifecycle events to settle before the first tap, but invalidates a run that loses foreground after the journey starts.

From `refAInery-helm` with the normal iOS build prerequisites and submodules:

```sh
make bench-rec                          # complete host journey check, not phone data
bash scripts/bench_kuromame.sh 3         # build, install, three launches
bash scripts/bench_kuromame.sh --reuse 3 # rerun an unchanged IPA only
```

The default command runs `podman compose run --rm -e HELM_BENCHMARK=rec ios-preview`. It installs **only** `build/ios-bench/HELMbench.ipa` (`test.refainery.helmbench`), with its own sandbox and URL scheme. The normal client and its profile are not used. A host-side `flock` serializes access across worktrees (a second runner refuses to start). The runner stops only HELMbench between launches and verifies it exited; if SDL swallows SIGTERM the runner force-stops this disposable app. No NOC, Keychain, network worker, media downloads or personal data. No production frame-rate or logging change.

Each invocation prints a new `build/kuromame/<run>/` directory. Keep `target.txt` (device, checkout status and IPA hash), `run-*.log` (raw samples), and `summary.json` together. `--reuse` records the **current checkout**, not necessarily the source of the cached binary; match the IPA hash. A missing fresh trace, wrong route, empty fixture, stationary scroll, lost foreground, buffer overflow or failed delay control invalidates a run. An organically slow action is a measurement if the expected content still appears and settles within the 10 s action deadline and the complete sweep fits in 220 s. On a benchmark error, keep the partial trace and error line; they are not a baseline.

Before publishing `summary.json`, the runner requires the current header and
complete journey: standard v2 (113 actions), deep v3 (53), extras v8 (126), or
extras-player v9 (154). Each trace must contain unique declarations, the expected
ordered milestones and final steps, and both working stall controls. All launches
must have identical ordered action declarations (names, kinds, slide phases, stall
delays and deep targets). Rejected captures keep their raw logs but get no summary.
To apply the same gate offline, use `python3 -B scripts/rec_benchmark.py --expect-current --expect-variant <variant> run-*.log`.
Omit `--expect-current` for historical analysis, including the older 36-action
standard v2 and v1 captures.

```sh
# Set BEFORE and AFTER to the two printed evidence directories.
python3 -B scripts/compare_kuromame.py "$BEFORE" "$AFTER" > comparison.tsv
python3 -B scripts/rec_benchmark.py "$BEFORE"/run-*.log "$AFTER"/run-*.log
python3 -B scripts/rec_benchmark.py --json "$BEFORE"/run-1.log
```

The comparison matches device, run filenames, renderer, VSync flag, viewport,
fixture counts, exact trace version, and the ordered actions (including their
slide phase counts and injected stalls). It validates the positive controls and excludes them from all
performance rows and totals. In the TSV, `a_` is BEFORE and `b_` is AFTER:

- **Action rows** show launch medians for first, ready and settle times, and the
  worst pre-ready wait for a tap. For slides, `unclipped_ready_med_ms` uses
  the first ready present with no remaining slide, rather than treating an
  early, partially visible pane as fully readable. Wait is separate from
  cadence: v2 taps use every post-ready gap, while drags and slides use all
  their inter-present gaps.
  Consecutive scripted taps are separate actions, 700 ms apart after settlement;
  adjacency says nothing about whether either tap waited for disambiguation.
  `all_gap_max_ms` also includes pre-ready inter-present gaps, but not time to
  the first present. Cadence percentiles are medians over launches with a
  cadence sample. A blank means unavailable or not applicable, not zero.
- **Run rows** show the worst cadence gap and its action, frame and budget-loss
  counts, and counts of slides with partially or completely skipped interior
  phases. A partial skip shows some but not all possible interior phases; a
  complete skip shows none when at least one was possible. On action rows, the
  same skip columns count how many launches had each outcome.

## What runs

The test seeds committed SQLite projections in HELMbench's own sandbox. The four phone variants use distinct fixture database names and reset that variant's database and SQLite sidecars before seeding on every launch. The runner verifies the fresh trace's process ID and database path and stops HELMbench after each launch, including errors. On the host, `make bench-rec` uses SDL dummy video at the phone's logical size and a temporary database/media directory under `build/`. Both use the normal list prefetcher. The first open is process-cold, **not** a cold filesystem cache: seeding runs on every launch.

After the home animation, the driver sends pointer down/up through the normal shared touch router:

- **Podcasts:** 64 shows and 6,144 unread episodes. Open REC → Podcasts → Up Next → episode notes; back, scroll with momentum, repeat with an intentional stall, and reopen Podcasts warm. Back is repeated with an intentional stall.
- **YouTube:** 32 cached synthetic playlists, 96 distinct synthetic videos in the first playlist. Open the catalog and the populated playlist, scroll both, and back out. No playback, transfer, real artwork or network timing.
- **FLOOR:** 384 managed goals, 384 standalone Pi sessions, plus a child agent on the selected goal. Open the goal's 160-message transcript. Tap a visible Markdown block in the final answer to open the full reader, scroll, tap Done, then reopen the same answer warm and dismiss again. Verify the selected message and the parsed heading, table, code and end marker of the 36-section document. Readiness requires text in the painted viewport, not layout of the unread tail; the reader drag must finish its pending scroll. Scroll the chat, visit Agents, go back and scroll Goals, switch scope to Pi, open a standalone session, go back, scroll the session list and return Home.
- **MESS:** 192 conversations, a 128-message chat with a 24-reply thread, and a 64-envelope read-only inbox. Open a real message bubble, inspect its quote, follow Replies and scroll the thread, chat and chat list. Navigate through the mail account and folders; open a cached Markdown message and scroll both the message and inbox.
- **BUNK:** 768 contacts, two calendars, and 16 events on the device's launch date. Open Contacts, Sections, and a populated contact; scroll the card and list. Open Calendar, the calendar sources and month chooser, and an occurrence; scroll the agenda. The benchmark-only room gate reads the synthetic replica without starting or authenticating a worker. BUNK back navigation that intentionally discards outgoing private content is measured as a tap, not a skipped slide.
- **REC extras:** 32 News feeds and 96 articles in the selected feed; open and scroll an authored article and scroll the feed. Open Podcast settings, toggle the isolated network preference and restore it. Open and cancel the offline video dialog; visit and scroll 16 cached History entries, open one, and visit Downloads → REC jobs → an offline failure detail.
- **Sync Status:** Open and dismiss the global sheet with a cached YouTube sync failure. No refresh, account setup or credential input. The preference toggle never starts a media worker.

The default sweep has 113 actions, including the original 36. Compare like actions, but note that Home now paints the BUNK room as well and the new projections coexist in the same cache. Each action checks the expected surface and relevant contents. The driver coalesces late moves in a fixed 400 ms drag; it does not replay missed inputs faster to catch up. No fixture invokes screen setup or navigation directly.

Two **positive controls**, excluded from performance comparisons:

- `control-scroll`: block the UI thread for 100 ms during the second drag. The trace must include a corresponding gap. Look at **max**, not only p99: a single missed beat can fall beyond p99.
- `control-back`: block for 220 ms after the Back action starts, longer than the 167 ms slide. The summary must show a delayed response and zero intermediate phases. Compare with `back-to-rec`.

## Optional deep-scroll stress

```sh
HELM_BENCH_DEEP=1 make -j4 bench-rec                    # host, build/rec-bench-deep.log
HELM_BENCH_DEEP=1 bash scripts/bench_kuromame.sh 3      # build/install deep HELMbench, 3 launches
HELM_BENCH_DEEP=1 bash scripts/bench_kuromame.sh --reuse 3
```

The 53-action deep run adds 17 named `stress-*` legs to the first 36 actions of the normal journey, through FLOOR → Home. It uses the same fixtures, controls, isolated app identity and touch router. It leaves MESS, BUNK, REC extras and Sync Status to the default 113-action v2 sweep so the stress legs fit the existing time and frame limits. The deep runner uses `build/ios-bench-deep/HELMbench.ipa`; `--reuse` checks the variant before installing. Both variants share the disposable app on the phone, not the primary app. Run normal and deep separately and keep each run's evidence directory. Compare matching `stress-*` legs across deep runs; the state/cache paths of some later normal actions differ in the deep run.

- **FLOOR chat:** from the recent transcript, swipe to older messages, reverse towards newer ones, then reverse again. Each leg requires at least three window-origin changes in its direction. The probe checks the expected message ID and painted Markdown preview of each intersecting row.
- **FLOOR Markdown:** scroll through the authored report to its last visible marker and back to the heading at offset zero. Every leg must show painted table and code text, including the deep and return legs. The probe inspects only the laid-out, clipped rows and excludes legitimate spacing from missing content; it never extends layout itself.
- **FLOOR Goals, YouTube playlist and Podcasts Up Next:** scroll out to at least leading rows 110, 80 and 150 respectively, then reverse and settle at the top. The probe checks fixture IDs/titles for all intersecting rows, not just list counts or the first cached item. Playlist and Up Next must move their cache window multiple times in each direction. The goal catalog is materialized, so no refill requirement applies there.

Each leg uses a bounded series of 200 ms touch strokes sampled on the same nominal 60 Hz grid. Between list strokes the app can coast normally. The Markdown reader has no fling: the next iteration re-presses so the next move is due one input beat later. No direct scroll writes or forced presents. A leg must settle with content, reach its signed row target, and move at least 12 **presented** leading rows in the intended direction. A wrong fixture row fails the run. A transient blank during a refill is a measurement, not a pass for that frame. The existing 10 s action, 220 s sweep and 8,192 frame limits still apply; a deep leg also has a 40-stroke cap.

Compare two deep directories with the same TSV command. The ordered deep-leg targets, minimum refill counts and required Markdown markers must also match; the comparer rejects a standard-vs-deep pair. Deep action rows include scroll distance, median missing-content frames and the worst consecutive missing streak across launches. Deep run rows report total missing-content frames and the worst streak for that run. Ordinary actions leave these fields blank, and standard comparisons keep their existing columns.

The v3 analyzer prints clipped viewport row span, starting/settled leading row, window changes (laid-out row count changes for Markdown), Markdown flags (`1` table, `2` code, `4` heading, `8` tail), and `missing` / `max-streak` per leg. JSON includes per-leg and journey totals for presented frames with any missing expected viewport content. This counts partial blanks and blanks after first readiness, not time between presents. Failure logs retain the partial frame trace and the failing leg's progress and missing count. Inspect cadence and missing content together: a blank present can still meet the timing budget, and re-press gaps are included in a leg's cadence. The viewport probe checks submitted draw geometry and render inputs, not actual display pixels.

To isolate chat preparation from the scripted sweep, run `make build/render-loop-test`
then `SDL_VIDEODRIVER=dummy build/render-loop-test --floor-profile`. This host-only
fixture reports each refill in both directions, new preview layouts, page and
document queries, prepare time, and prepare plus draw time. It also times a saved
anchor lookup. The regression tests assert viewport coverage and bounded first
refill work without treating host wall times as phone budgets.

## Optional supplemental screens

```sh
HELM_BENCH_EXTRAS=1 make -j4 bench-rec                 # host, build/rec-bench-extras.log
# On the machine that runs the kuromame runner, stage the pinned SDL archive locally:
install -Dm644 /path/to/SDL2-2.0.3.tar.gz build/ios-bench-extras/SDL2-2.0.3.tar.gz
HELM_BENCH_EXTRAS=1 bash scripts/bench_kuromame.sh 3   # build/install, 3 launches
HELM_BENCH_EXTRAS=1 bash scripts/bench_kuromame.sh --reuse 3
```

Use the existing kuromame setup described above and locally available pinned dependencies, preview image and SDK. The extras build also accepts the SDL archive already cached under `build/ios-bench/` or `build/ios-preview/`; it verifies the hash and will not download the archive. Do not combine `HELM_BENCH_DEEP` and `HELM_BENCH_EXTRAS`. The extras runner requires the extras IPA at `build/ios-bench-extras/HELMbench.ipa`. It checks the IPA variant before deployment and requires a fresh, complete current trace after launch, even with `--reuse`. The builds use the disposable HELMbench bundle; extras uses `helmbench-extras.sqlite` within its sandbox so its changed projections and preferences do not alter standard/deep runs.

The 126-action v8 journey keeps all 116 v6 actions (including the original 91 v4 actions, the normal REC warm/cold path, and both injected delay controls). It covers:

| Area | Supplemental checks |
| --- | --- |
| FLOOR | Blank New Goal and disabled Submit; agent, priority, time-limit and thinking choices with local selection reflected in the form; Cancel; oldest/newest and unread on/off against the visible goals; More open and cancel; transcript tier choices (keep Conversation); Agents roster and the selected worker's transcript; real offline Statistics screen. Switch Goals → All and open the combined job/run/session transcript, the run-only transcript and the queued job's waiting detail from their rows. Two ordinary goals become the run-only and job-only fixtures, keeping the managed unit count unchanged. |
| BUNK | Calendar previous/next month, select a different month in the picker, then return to the populated launch day via Today. Empty adjacent agendas are real; no calendar visibility or week-start preference changes. |
| News | All Articles, Unread (two active articles), and History (one article from a known inactive feed). Check displayed IDs, titles and unread state without opening or marking any article. |
| Podcasts | In Progress, Unplayed, empty Downloaded, listening History → notes, Played, All Episodes, and a swipe to the first show and its episodes. |
| YouTube downloads | REC Jobs, a cached failed This Device job, its detail and linked video, and the empty On REC / On This Device copy lists. |
| MESS photos | Open two synthetic conversations from Chats, tap the visible media bubble to open its photo, then tap Done and return to the chat list. The two decoded patterns are 256×192 and 1024×768; both textures are uploaded before the sweep. This measures warm presentation and dismissal, not download, storage, decoding, or upload latency. |
| Mail | Cached original message → Thread → Next → Previous → Message. The two thread members intentionally share a message ID across Inbox and Archive but have distinct rendered bodies; the end controls must be disabled. |
| Home | After Hours → Cleanroom → After Hours, including settling of the palette transition. |

The test checks fixture IDs, visible row content, clipped controls and reader geometry through the normal renderer, not screen pixels. It never focuses an editor, submits, marks, plays, copies to the clipboard or starts a worker. No real tier changes, populated statistics, More commands, goal form paging/typing, download/transfer/playback, storage reconciliation, or live Mail actions are measured here. In particular, Stats has no offline chart projection, and the downloaded/copy lists intentionally exercise their genuine empty states. Other standard and deep paths remain separate. Compare extras only against matching extras fixtures and keep the raw traces plus `target.txt` and `summary.json`; host dummy-renderer results are not kuromame measurements.

### Optional local player tail (`extras-player`)

```sh
HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 make -j4 bench-rec
# Trace: build/rec-bench-extras-player.log
```

The 154-action v9 run adds the v8 photo leg to all 144 v7 actions, including the 28 player actions. It mounts the local player only after the 126 extras actions, including the empty copy lists. It taps a playable YouTube playlist row, verifies playing and a visible video surface, hides and restores the chrome, then pauses. It taps Scale Fill/Fit and Audio Only/Show Video, checks the session flags and whether the video surface is visible, and taps Done back to the playlist. It opens a downloaded episode's notes and taps Play, waits for playback, pauses, opens the rate menu, selects 1.25×, resumes, and checks that Done returns to those notes without stopping the session. It backs out to REC and opens the actual Now Playing row, checking that the same episode is still playing at 1.25× without rewinding. Done closes the player again, then the driver stops synthetic playback. This is not a download, seek, end-of-item, remote-control, interruption, or pixel/compositor test.

The fixed fixtures are a 32×32 H.264 pattern with no audio track and a silent AAC podcast, each 32 seconds and at most 32 KiB. They are generated with local `ffmpeg` (lavfi, libx264 and AAC); only `build/helmbench-player/fixtures.h` is retained. The app publishes exact copies into an isolated media namespace and uses the normal podcast cache, playlist loader, leases and shared session. iOS uses its own `helmbench-extras-player.sqlite` within the disposable HELMbench sandbox, not the normal app's database. No worker, credentials, transfer, progress outbox, background audio mode, or system Now Playing publication. The native adapter uses a mixing ambient audio session for this build. Linux uses the existing host adapter: it tests leases, app state and rendering, not decoding or device timing.

Build offline from this worktree using the `ios-preview` Compose service, the already-local pinned Altivec image and read-only SDK volume:

```sh
python3 -B scripts/prepare_bench_players.py
install -Dm644 /path/to/SDL2-2.0.3.tar.gz build/ios-bench-extras-player/SDL2-2.0.3.tar.gz
export COMPOSE_PROJECT_NAME=refainery-helm
export ALTIVEC_IMAGE=ghcr.io/jeffreybergier/altivec-intelligence@sha256:22033c360ff94b6cee232a010514399c52414338c8324cd52fe0525bf8233383
podman image exists "$ALTIVEC_IMAGE" && podman volume exists refainery-helm_altivec-sdk-modern &&
  HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 bash scripts/bench_kuromame.sh 3
```

The builder verifies the SDL 2.0.3 archive and signs the armv7 + arm64 benchmark IPA. If you choose to run it on the designated phone, use `HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 bash scripts/bench_kuromame.sh --reuse 3`. This installs/relaunches **only HELMbench**; the runner needs SSH for deployment and trace retrieval, not media or app traffic. Native decoding/compositing, sandbox lease behavior and 1.25× acknowledgement need on-phone confirmation. A missing fixture, unavailable decoder or rejected control fails the trace; nothing falls back to remote media. Omit `HELM_BENCH_PLAYERS` for the v8 extras suite.

## Reading a trace

`SDL_GetPerformanceCounter` timestamps the real main loop. Frames are buffered in memory and exported **after** the journey. The header reports the renderer, SDL's VSync *flag*, logical size, fixture count and measured mean clock-read cost. The iPhone GLES2 renderer can report `vsync=False` despite HELM requesting VSync. Keep the normal scheduler: forcing continuous redraw would turn clean idle periods into artificial work and potentially mask the problem. The 60 Hz target is a **budget**, not a claim of physical scanout. `SDL_RenderPresent` return is the submission boundary, not a camera measurement. Scripted input excludes digitizer and OS delivery time.

- **first / ready / end** (ms): tap release (pointer-down for a drag) to the first present, to the first present with the expected content, and to a present with that content and no remaining route/sheet motion or momentum. A press-feedback frame is not a ready frame. Room opens wait past the diorama and fully veiled midpoint; room exits wait for the live Home, not the departing room. The Markdown tap takes the normal single-tap path and waits for the double-tap window before opening; the reader must actually present text, not just exist in memory. The timeout does not force redraws while waiting for data. In older v2 traces room `ready` can precede visible list content; first/end/phases remain comparable. On v1 traces `ready` is unknown.
- **first motion** (ms, slides only): first presented phase past the start. For a skipped slide this is already the endpoint. `0/9 SKIPPED` catches a main-thread stall even if the next two presents are close together. Distinct intermediate phases exclude both endpoints. Drag travel is the range of presented logical list or reader positions; the driver also checks net movement from the starting position.
- **gap**: nearest-rank p50/p95/p99 and maximum between consecutive presents *within one action*. For historical comparison, `interval_ms` still starts at readiness for non-slide taps. Use `all_interval_ms` (**all max** in the table) for cadence from the first present, and **to-ready max** for taps: the longest wait from tap release to the first present or between any two presents through the ready frame, whichever is larger. This includes intentional waits such as Markdown tap disambiguation, not just work on the UI thread. No press hold or inter-action pause is counted. An action with only one present has no inter-present interval. `over_budget` counts strict gaps over 1000/60 ms, including small scheduling jitter. `estimated_misses` sums `max(0, round(gap / budget) - 1)`; neither measures dropped hardware frames. RF-SW-HELM-020 scroll targets: p95 ≤16.67 ms and p99 ≤33.33 ms.
- **update / draw / present**: wall time before draw (including dispatch, effects and preparation), inside draw, and in `SDL_RenderPresent` for rendered iterations. These are separate distributions, not additive percentiles. Gaps also include waits. SQL counts UI connection statements, not worker queries or SQL duration. Bakes count text cache misses. The trace callback, clock reads and sample copies have nonzero overhead; the clock figure is not a correction for the whole probe. Existing application logging stays enabled.
- Raw v2 `perf: frame` fields: elapsed, update, draw and present in counter ticks (frequency in `perf: begin`), slide phases remaining, scroll position, UI SQL statements since the previous sample, text bakes and readiness (`0` waiting, `1` ready, `2` settled). Actions declare `slide`, `tap` or `drag`; the header records the fixture sizes. The v3 deep header retains the same fixture fields. Its `deep` actions append a signed one-based target, minimum directional window changes and required Markdown bitmask. Only deep frames append the clipped first/end rows, window origin or laid-out prefix size, missing flag and visible Markdown bitmask. All supplemental versions retain the v2 frame layout. The analyzer still reads historical v4/v5 (91/110 actions) and v6/v7 (116/144 actions) captures. New v8/v9 captures require the complete in-order photo leg. The comparer only pairs identical trace versions, even within one variant. No message text or SQL is exported from the phone. The analyzer also reads the original REC-only trace format.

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

## Extending the screen sweep

1. Follow the module fixture/check headers (`source/tests/bench_floor.h`, `source/tests/bench_rec.h`) and register new fixtures in `bench_seed`. Use deterministic synthetic committed data. Keep fixture sizes constant across revisions. Do not enable real profiles, activate real accounts, or write to live services.
2. Add named actions to `journey` in `source/tests/rec_benchmark.h`. A room or slide taps a real control ID (including `ELEM_ROWS + index` or `ELEM_BACK`); non-slide taps declare the expected layer, and drags specify the finger direction. Validate the visible content, not just the route. Use actual painted geometry when there is no rectangular control ID. Keep unique labels for repeats. If the current journey changes, update the corresponding count, milestones or tail in `scripts/rec_benchmark.py` and its tests; keep historical analysis separate. Do not call destination setup directly or remove the positive controls.
3. Run `make bench-rec` before using the phone. The runner has an 8,192-frame buffer, a 10 s deadline per action, and a 220 s total sweep limit. Split long sweeps rather than raising bounds indefinitely. Coordinate exclusive access. The original `make bench` remains the separate MESS/idle test.
4. Rebuild and run at least three phone launches per revision. Compare matching fixtures and actions: medians, worst gaps, skipped phases and outliers. Separate warm opens and exclude `control-` rows (`control_ms != 0`). Keep raw evidence under `build/`, not in Git. Report untested paths separately; synthetic offline timing does not prove performance during sync.
