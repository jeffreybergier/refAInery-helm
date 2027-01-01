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
complete journey: standard v2 (113 actions), deep v3 (53), extras v8 (126),
extras-player v9 (154), [renderer replay](../tasks/floor-conversation/verification.md) v10 (53),
[large REC and FLOOR](#large-rec-and-floor-workload-v12) v12 (61), or [artwork](#cached-rec-artwork-v14-and-v15) v14/v15 or [prepared](#prepared-artwork-v16) v16 (61). Each trace must contain unique declarations, the expected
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

The test seeds committed SQLite projections in HELMbench's own sandbox. The phone variants use distinct fixture database names and reset that variant's database and SQLite sidecars before seeding on every launch. The runner verifies the fresh trace's process ID and database path and stops HELMbench after each launch, including errors. On the host, `make bench-rec` uses SDL dummy video at the phone's logical size and a temporary database/media directory under `build/`. Both use the normal list prefetcher. The first open is process-cold, **not** a cold filesystem cache: seeding runs on every launch.

After the home animation, the driver sends pointer down/up through the normal shared touch router:

- **Podcasts:** 64 shows and 6,144 unread episodes. Open REC → Podcasts → Up Next → episode notes; back, scroll with momentum, repeat with an intentional stall, and reopen Podcasts warm. Back is repeated with an intentional stall.
- **YouTube:** 32 cached synthetic playlists, 96 distinct synthetic videos in the first playlist. Open the catalog and the populated playlist, scroll both, and back out. No playback, transfer, real artwork or network timing.
- **FLOOR:** 384 managed goals, 384 standalone Pi sessions, plus a child agent on the selected goal. Open the goal's 160-message transcript. Tap a visible Markdown block in the final answer to open the full reader, scroll, tap Done, then reopen the same answer warm and dismiss again. Verify the selected message and the parsed heading, table, code and end marker of the 36-section document. Readiness requires text in the painted viewport, not layout of the unread tail; the reader drag must finish its pending scroll. Scroll the chat, visit Agents, go back and scroll Goals, switch scope to Pi, open a standalone session, go back, scroll the session list and return Home.
- **MESS:** 192 conversations, a 128-message chat with a 24-reply thread, and a 64-envelope read-only inbox. Open a real message bubble, inspect its quote, follow Replies and scroll the thread, chat and chat list. Navigate through the mail account and folders; open a cached Markdown message and scroll both the message and inbox.
- **BUNK:** 768 contacts, two calendars, and 16 events on the device's launch date. Open Contacts, Sections, and a populated contact; scroll the card and list. Open Calendar, the calendar sources and month chooser, and an occurrence; scroll the agenda. The benchmark-only room gate reads the synthetic replica without starting or authenticating a worker. Back discards private content immediately and measures the restored parent’s slide. Only the final return from BUNK to Home is a tap without a slide.
- **REC extras:** 32 News feeds and 96 articles in the selected feed; open and scroll an authored article and scroll the feed. Open Podcast settings, toggle the isolated network preference and restore it. Open and cancel the offline video dialog; visit and scroll 16 cached History entries, open one, and visit Downloads → REC jobs → an offline failure detail.
- **Sync Status:** Open and dismiss the global sheet with a cached YouTube sync failure. No refresh, account setup or credential input. The preference toggle never starts a media worker.

The default sweep has 113 actions, including the original 36. Compare like actions, but note that Home now paints the BUNK room as well and the new projections coexist in the same cache. Each action checks the expected surface and relevant contents. The driver coalesces late moves in a fixed 400 ms drag; it does not replay missed inputs faster to catch up. No fixture invokes screen setup or navigation directly.

Two **positive controls**, excluded from performance comparisons:

- `control-scroll`: block the UI thread for 100 ms during the second drag. The trace must include a corresponding gap. Look at **max**, not only p99: a single missed beat can fall beyond p99.
- `control-back`: block for 220 ms after the Back action starts, longer than the 167 ms slide. The summary must show a delayed response and zero intermediate phases. Compare with `back-to-rec`.

## Large REC and FLOOR workload (v12)

`HELM_BENCH_LARGE=1` selects a 61-action stress run with its own `helmbench-large.sqlite` and `build/ios-bench-large/HELMbench.ipa`. Use this flag alone. Rebuild before using `--reuse`. Compare v12 against v12; v3 remains a separate control. The previous sparse-queue v11 traces are historical only.

```sh
HELM_BENCH_LARGE=1 make -j4 bench-rec
HELM_BENCH_LARGE=1 bash scripts/bench_kuromame.sh 3
```

No private data, replay file, account or NOC is required. The deep-scroll probes verify visible IDs and content. The run keeps the 10 s action and 220 s sweep limits and both stall controls, with room for 16,384 frame samples for the additional legs.

- **Podcasts:** 32,768 episodes across 96 active and 32 inactive shows, 2,048 cached notes and 224 in-progress episodes. Scroll 14,336 Up Next rows (`stress-queue-*`) and 28,672 All rows (`stress-episodes-*`) in both directions. The probes check opposite date orders with ascending IDs within ties.
- **YouTube:** 64 populated playlists, 4,125 memberships, 3,071 distinct videos and 32 history entries. The first playlist has 1,024 videos (`videos` in the trace); later lists reuse some. Both media lists mix short and long multilingual titles.
- **FLOOR:** 1,024 managed goals, 1,024 standalone Pi sessions and 96 delegates (2,144 sessions total). The selected goal interleaves 272 rounds from the lead and every worker, then a 40-section Markdown report. HELM merges 26,385 entries from 97 separate transcripts. Deep-scroll that conversation, open the Agents sheet, select and scroll a 272-message worker, then open and scroll a 2,048-message standalone Pi session. These are genuine session rows and documents, not the pre-merged replay.

This measures offline list work, not total device storage, artwork decoding, download activity, sync contention or cold filesystem I/O. The large fixture is intentionally larger than the observed catalogs; it is not a replica of a particular database.

## Cached REC artwork (v14 and v15)

Use `HELM_BENCH_ARTWORK=1` alone. It repeats the v12 workload, with the same journeys, identities and movement targets, in `helmbench-artwork.sqlite`. Keep v12 as the no-art control. For a paired phone comparison, use the same checkout, device, orientation and number of launches:

```sh
HELM_BENCH_ARTWORK=1 make -j4 bench-rec                 # host smoke test only
HELM_BENCH_LARGE=1 bash scripts/bench_kuromame.sh 3    # BEFORE
HELM_BENCH_ARTWORK=1 bash scripts/bench_kuromame.sh 3  # AFTER
python3 -B scripts/compare_kuromame.py --artwork "$BEFORE" "$AFTER" > build/artwork.tsv
```

Set `BEFORE` and `AFTER` to the respective evidence directories. The explicit `--artwork` mode accepts v12 → v14 (or historical v12 → v13) and v14 → v15 or v15 → v16. It keeps the normal device, fixture, journey, controls and gesture checks. Without it, comparison still requires identical trace versions.

- **Standard artwork (v14, same workload as v13).** Before timing, generate 16 patterns each at 256×256 (podcast covers) and 320×180 (YouTube). Store separate compressed blobs for each covered key in the normal SQLite asset cache: the first 1,024 and last 512 active podcast rows with artwork, all 64 playlist covers and all 1,024 videos in the selected playlist. No textures are preloaded. Neither seeding nor filesystem cache coldness is measured.
- **Heavy artwork (v15).** Use `HELM_BENCH_HEAVY=1` alone instead of `HELM_BENCH_ARTWORK=1`, with v14 as BEFORE. Separate `ios-bench-heavy` IPA and `helmbench-heavy.sqlite`. The front podcast range extends to 5,120 rows. Width varies from 336 to 384 pixels, with deterministic RGB grain, square covers and 16:9 thumbnails. Require at least 400 MB of compressed data (allow space for both database and WAL). This jointly stresses decode, texture budgets and cache size; it does not isolate any one of them. No production assets are used.
- **While scrolling.** Visible rows request images on demand. Podcast lists also look up cached covers for up to nine rows ahead and three behind, within the mounted page and spare preview slots. Visible misses have priority. When the viewport changes, queued predictions are replaced; an in-flight read can finish. An isolated decoder thread reads local assets, updates their cache usage and decodes pixels. The renderer uploads them via the normal podcast preview and YouTube texture caches. The reverse legs revisit evicted entries. There is no NOC profile, network fallback, live sync, player or background downloader. The shared test decoder models local cache work, not production worker scheduling or network latency.
- **Evidence.** `summary.json` includes successful texture uploads, errors, and per-surface `draws` and `attempts` (eligible row draws, not distinct items or display frames). Their difference counts placeholder draws, including initial loads. This is separate from the deep probe's missing text/row count. A valid capture requires more uploads than the respective 24/64 cache slots, no recorded decode/upload errors and textured draws on **each** of Up Next, All, the YouTube catalog and playlist. Review coverage alongside frame gaps: a low draw ratio can look deceptively fast.

### Stationary podcast gate

Before, between and after the long swipes on Up Next and All Episodes, the artwork builds check the visible keyed covers twice in each existing 700 ms pause, about 200 ms apart. Both samples must have every eligible cover resident, with no additional podcast uploads between samples. A failed check aborts the sweep. `stationary:` lines in new raw logs show the counts. The probe does not request images, change recency, or force a redraw. Earlier v14/v15 traces lack this gate; compare the same gestures and fixture sizes, not historical stationary checks.

The v14/v15 controls request a bounded podcast thumbnail from an original on each cache miss. The player uses a separate full-size texture. Neither the 24 preview slots nor the byte budget increased. Compare coverage, stationary checks, uploads and frame gaps together.

## Prepared artwork (v16)

```sh
HELM_BENCH_PREPARED=1 make -j4 bench-rec
HELM_BENCH_PREPARED=1 bash scripts/bench_kuromame.sh 3
python3 -B scripts/compare_kuromame.py --artwork "$HEAVY" "$PREPARED"
```

Use this mode alone. It uses `ios-bench-prepared` and `helmbench-prepared.sqlite`. Keep the original v15 inputs, controls and gestures. Before timing, process each of 32 patterns once with the production recipe, persisting distinct derivative bodies for 5,069 podcast and 1,088 YouTube keys. No texture warming. `perf: variants` reports prepared count, additional compressed bytes and unprepared reads. Reject incomplete libraries and any unprepared read. The worker reads the prepared SQLite rows and decodes them without resizing. Video lookahead is enabled here, not on the historical controls; the comparison measures the combined change, not the isolated effect of resizing.

This is a synthetic steady-state display test. It does not time first synchronization, per-item preparation, migration or network contention. The isolated worker is not the production sync scheduler. Stationary gates cover podcasts only; report video draw coverage independently. See [image storage and scheduling](images.md).

### Reading the artwork timings

`perf: cache` gives compressed bytes. `perf: cost` gives operation, count, total ticks and peak ticks over the run, including pauses. `summary.json` converts to mean and max milliseconds. Worker `read` includes SQLite lookup, copying and cache touch; `decode` includes video resizing. These run concurrently, not on the render thread. `lock` times main-thread queue mutex acquisition. `create`, `upload` and `evict` time SDL texture creation, update and eviction calls, not asynchronous GPU completion. `drain` times the entire per-tick result handoff including any nested operations; **do not sum** these columns.

For v14/v15/v16, those five main-thread tick totals prefix each `perf: frame` record in that order. `worst_gap_frame` is the zero-based later frame of the largest inter-presentation gap (frame zero for a single sample); `worst_gap_art_ms` reports its actual operations. `peak_art_ms` instead gives independent per-action maxima. A long update with a short drain does not by itself implicate the decoder or GPU. Check coverage and upload counts for churn as well as gaps.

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
HELM_BENCH_EXTRAS=1 bash scripts/bench_kuromame.sh 3   # build/install, 3 launches
HELM_BENCH_EXTRAS=1 bash scripts/bench_kuromame.sh --reuse 3
```

Use the existing kuromame setup above with the [same Altivec SDL image and SDK as the normal iOS build](../README.md#build-and-check). No previous preview or SDL source archive is needed. Do not combine `HELM_BENCH_DEEP` and `HELM_BENCH_EXTRAS`. The extras runner requires the extras IPA at `build/ios-bench-extras/HELMbench.ipa`. It checks the IPA variant before deployment and requires a fresh, complete current trace after launch, even with `--reuse`. The builds use the disposable HELMbench bundle; extras uses `helmbench-extras.sqlite` within its sandbox so its changed projections and preferences do not alter standard/deep runs.

The 126-action v8 journey keeps all 116 v6 actions (including the original 91 v4 actions, the normal REC warm/cold path, and both injected delay controls). It covers:

| Area | Supplemental checks |
| --- | --- |
| FLOOR | Blank New Goal and disabled Submit; agent, priority, time-limit and thinking choices with local selection reflected in the form; Cancel; oldest/newest and unread on/off against the visible goals; open and cancel the conversation order menu; All Agents including the worker note; fold and reveal all four transcript tiers (keep Chat); Agents roster and the selected worker's transcript; real offline Stats screen. Switch Goals → All and open the combined job/run/session transcript, the run-only transcript and the queued job's waiting detail from their rows. Two ordinary goals become the run-only and job-only fixtures, keeping the managed unit count unchanged. |
| BUNK | Calendar previous/next month, select a different month in the picker, then return to the populated launch day via Today. Empty adjacent agendas are real; no calendar visibility or week-start preference changes. |
| News | All Articles, Unread (two active articles), and History (one article from a known inactive feed). Check displayed IDs, titles and unread state without opening or marking any article. |
| Podcasts | In Progress, Unplayed, empty Downloaded, listening History → notes, Played, All Episodes, and a swipe to the first show and its episodes. |
| YouTube downloads | REC Jobs, a cached failed This Device job, its detail and linked video, and the empty On REC / On This Device copy lists. |
| MESS photos | Open two synthetic conversations from Chats, tap the visible media bubble to open its photo, then tap Done and return to the chat list. The two decoded patterns are 256×192 and 1024×768; both textures are uploaded before the sweep. This measures warm presentation and dismissal, not download, storage, decoding, or upload latency. |
| Mail | Cached original message → Thread → Next → Previous → Message. The two thread members intentionally share a message ID across Inbox and Archive but have distinct rendered bodies; the end controls must be disabled. |
| Home | After Hours → Cleanroom → After Hours, including settling of the palette transition. |

The test checks fixture IDs, visible row content, clipped controls and reader geometry through the normal renderer, not screen pixels. It never focuses an editor, submits, marks, plays, copies to the clipboard or starts a worker. No real tier changes, populated statistics, conversation commands, goal form paging/typing, download/transfer/playback, storage reconciliation, or live Mail actions are measured here. In particular, Stats has no offline chart projection, and the downloaded/copy lists intentionally exercise their genuine empty states. Other standard and deep paths remain separate. Compare extras only against matching extras fixtures and keep the raw traces plus `target.txt` and `summary.json`; host dummy-renderer results are not kuromame measurements.

### Optional local player tail (`extras-player`)

```sh
HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 make -j4 bench-rec
# Trace: build/rec-bench-extras-player.log
```

The 154-action v9 run adds the v8 photo leg to all 144 v7 actions, including the 28 player actions. It mounts the local player only after the 126 extras actions, including the empty copy lists. It taps a playable YouTube playlist row, verifies playing and a visible video surface, hides and restores the chrome, then pauses. It taps Scale Fill/Fit and Audio Only/Show Video, checks the session flags and whether the video surface is visible, and taps Done back to the playlist. It opens a downloaded episode's notes and taps Play, waits for playback, pauses, opens the rate menu, selects 1.25×, resumes, and checks that Done returns to those notes without stopping the session. It backs out to REC and opens the actual Now Playing row, checking that the same episode is still playing at 1.25× without rewinding. Done closes the player again, then the driver stops synthetic playback. This is not a download, seek, end-of-item, remote-control, interruption, or pixel/compositor test.

The fixed fixtures are a 32×32 H.264 pattern with no audio track and a silent AAC podcast, each 32 seconds and at most 32 KiB. They are generated with local `ffmpeg` (lavfi, libx264 and AAC); only `build/helmbench-player/fixtures.h` is retained. The app publishes exact copies into an isolated media namespace and uses the normal podcast cache, playlist loader, leases and shared session. iOS uses its own `helmbench-extras-player.sqlite` within the disposable HELMbench sandbox, not the normal app's database. No worker, credentials, transfer, progress outbox, background audio mode, or system Now Playing publication. The native adapter uses a mixing ambient audio session for this build. Linux uses the existing host adapter: it tests leases, app state and rendering, not decoding or device timing.

Build offline from this worktree using the `ios-preview` Compose service, the previously pulled Altivec image and read-only SDK volume:

```sh
python3 -B scripts/prepare_bench_players.py
export COMPOSE_PROJECT_NAME=${COMPOSE_PROJECT_NAME:-refainery-helm}
export ALTIVEC_IMAGE=${ALTIVEC_IMAGE:-ghcr.io/jeffreybergier/altivec-intelligence:latest}
podman image exists "$ALTIVEC_IMAGE" && podman volume exists "${COMPOSE_PROJECT_NAME}_altivec-sdk-modern" &&
  HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 bash scripts/bench_kuromame.sh 3
```

The builder checks both slices of the Altivec SDL and gfx archives and signs the armv7 + arm64 benchmark IPA. If you choose to run it on the designated phone, use `HELM_BENCH_EXTRAS=1 HELM_BENCH_PLAYERS=1 bash scripts/bench_kuromame.sh --reuse 3`. This installs/relaunches **only HELMbench**; the runner needs SSH for deployment and trace retrieval, not media or app traffic. Native decoding/compositing, sandbox lease behavior and 1.25× acknowledgement need on-phone confirmation. A missing fixture, unavailable decoder or rejected control fails the trace; nothing falls back to remote media. Omit `HELM_BENCH_PLAYERS` for the v8 extras suite.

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

## December 29–30, 2026 UTC: native release results

Matched standard v2 journeys (113 actions, three process launches per side):
`ae7916e` → exact release `56df6b0797dbd69fb44ce6e64652bedd6c2e1425`.
Kuromame only: iPhone5,2, iOS 8.4.1, OpenGL ES 2, 320×548 logical viewport,
SDL VSync flag off. One release launch lost foreground at `sync-status` and
was excluded; a fresh process on the byte-identical IPA replaced it.

| Standard v2 action | Baseline first / ready / settle (ms) | Release first / ready / settle (ms) |
| --- | ---: | ---: |
| FLOOR goal transcript | 119.0 / 137.2 / 183.4 | 24.6 / 30.5 / 180.7 |
| FLOOR standalone Pi transcript | 25.9 / 29.7 / 176.3 | 14.7 / 22.9 / 171.8 |
| FLOOR Markdown, cold | 4.0 / 597.0 / 697.4 | 4.2 / 393.4 / 683.4 |
| FLOOR Markdown, warm | 4.0 / 532.5 / 683.0 | 4.1 / 348.7 / 681.8 |
| Podcasts, cold | 285.4 / 299.0 / 299.0 | 24.0 / 33.3 / 177.9 |
| Podcasts → Up Next | 244.7 / 244.7 / 244.7 | 20.7 / 31.9 / 182.6 |
| Podcasts, warm | 264.3 / 266.8 / 266.8 | 10.7 / 23.0 / 171.5 |
| YouTube catalog | 33.9 / 56.8 / 177.7 | 18.0 / 29.8 / 175.1 |
| YouTube playlist | 33.3 / 53.8 / 186.5 | 19.5 / 31.6 / 174.2 |
| MESS chat | 110.9 / 135.4 / 184.5 | 29.3 / 32.9 / 183.8 |
| MESS message reader | 3.7 / 364.0 / 684.8 | 3.7 / 357.5 / 668.9 |

These are launch medians. First present can be feedback. Slide ready can
still be clipped: release Up Next was ready at 31.9 ms but unclipped at
182.6 ms (baseline 244.7 ms for both). The older room probe could precede
visible list content. Markdown also changed: baseline readiness required
full row layout, while release checks parsed structure and some painted
text, not a full viewport or the end of expensive drawing. Treat the ready
and settle values as trace milestones, not like-for-like reader speedups.
The 320 ms single/double-tap window is intentional: cold quiet gaps of
156–157 ms ended near 329 ms. Separate draw-heavy 46–53 ms cold gaps ended
at first ready in standard and could land just after it in deep. Warm
Markdown and MESS still had through-ready waits up to 149 and 158 ms.

**Standard cadence improved, but missed the one-beat p95 target.** Medians
of per-launch inter-present p95/p99 improved from 27.37/41.61 to 18.62/19.78
ms (worst max 96.28 → 35.75 ms). That series includes all slides and drags
but only post-ready tap gaps. With pre-ready inter-presents included, the
release medians were 18.66/20.03 ms and the worst gap 158.27 ms; neither
series includes input-to-first waits or pauses between actions. Scroll-only
p95/p99 went from 26.99/28.53 to 18.58/19.62 ms. All three release launches
missed p95 ≤16.67 ms and met p99 ≤33.33 ms for scroll; those are percentile
budgets, not a 60 Hz guarantee. Estimated missed beats went from
358/347/356 to 3/3/6; interior slide phases went from 448/454/449 of 666 to
666/666 in every launch. The ~35 ms BUNK agenda startup gap includes the
wait to cross the >5 logical-pixel gesture slop, not a 35 ms draw. Both
controls fired on every release launch: the 100 ms stall gave a 114–120 ms
scroll gap; the 220 ms Back took 224–225 ms to move and showed 0/9 phases.
These are scripted-input SDL present timings, not physical scanout,
hardware dropped frames, or touch-to-photon.

**Deep v3 (53 actions) is a separate comparison against already-optimized
`8a0c4b6`.** Cadence p95/p99 regressed from 18.20/23.29 to 19.38/23.97 ms;
estimated missed beats rose from 21/26/21 to 36/38/29. All 17 legs completed
per launch with zero missing-content presents in 12,603 probed release
frames (baseline 0/12,474); this does not count gaps between presents.
Standard and v9 do not have that per-frame missing-content probe.

**Extras-player v9 (154 actions) is supplemental, not part of standard.**
Against `11674e0`, cadence p95/p99 moved from 18.45/20.65 to 18.76/22.88 ms.
The ~52 ms first Podcast shows scroll gap is consistent with two scheduled
moves below slop, then capture on the third. Photo and local-player checks
passed, including YouTube chrome/scale/audio-only and reopening the same
playing podcast at 1.25× from Now Playing. Release first/ready/settle were
12.4/414.1/414.1 ms for YouTube Play and 5.7/656.6/656.6 ms for Podcast Play;
through-ready gaps reached 99 and 156 ms. Theme changes also had post-ready
gaps up to 39 ms. None of these is evidence of a playback speedup.

See the [supplemental coverage limits](#optional-supplemental-screens),
[connected cache upgrade](rec-upgrade.md), [optional catalog migration and
contention](media-open-migration.md#limits), and [writer-lock
measurements](rec-write-performance.md#integrated-write-profile-linux-2026-12-29-utc).
These offline fixtures do not measure connected sync, live writes/replay,
real downloads/transfers, or display pixels. The ignored local evidence
archive is `build/kuromame/20261230-release/` (raw traces, report, TSVs and
hashes). Revalidate the three release sets offline from the repo root:

```sh
for variant in standard deep extras-player; do
  python3 -B scripts/rec_benchmark.py --expect-current --expect-variant "$variant" \
    build/kuromame/20261230-release/"$variant"/run-*.log || exit
done
```
