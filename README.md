# refAInery HELM

HELM is one SDL2 application for iOS and the browser, with a native Mac preview. The WASM version is the permanent desktop client and the only [NOC browser UI](docs/browser.md). Switch between **After Hours** and **Cleanroom** with the sun or moon in the rightmost visible header. It moves with the sync indicator as panes open and close. The selection lives in the current profile's SQLite preferences. Tap MESS or FLOOR (or press 1 or 2) to enter. On compact displays, use Back to return to the previous screen. On desktop the factory starts centered, slides left as panels open, and recenters when the list closes. Use the × to close a panel. Machinery animates briefly on entry, hover or theme change, then settles to avoid idle redraws. The shell uses a standard home → list → detail stack; MESS and FLOOR share the scroll and composer machinery.

New panels slide in as a unit with no per-row entrance animation. Gravity takes 230 ms to reach the previous pane’s right edge (the screen’s left edge in compact mode), then rebounds 14 logical pixels and settles over 150 ms. If the strip is full, it moves left to make room and stops at contact. Only the new panel bounces.

Unread rows have a tinted background, accent stripe, dot and bold title in both lists. MESS opens **All Chats** (including unclassified Matrix rooms), **LINE**, and **Messages** (iMessage and SMS together) directly from its menu. All Chats distinguishes the services with badges. The scoped lists hide badges, and conversation titles omit redundant service suffixes. Numbers beside chat destinations count unread conversations, not messages. Opening, scrolling and restoring chats never send receipts. In MESS chats that support sending, the **checkmark** on the left of the composer sends both public and private Matrix receipts and advances the personal marker for the newest cached message. This is public. HELM disables Read after confirmation or a matching synced marker; a newer incoming message enables it again. Unconfirmed requests are never automatically retried. Without a provider flag, an outgoing last message is not presented as unread.

## Adding a control

Declare controls once in `source/shared/controls.h`, using pane-local logical coordinates. For example:

```c
theme_button(app, pass, app->multi && screen != HOME);
rf_control(pass, (RFControl){ .id = ELEM_QUEUE, .frame = queue_box(app),
  .title = "Queue", .disabled = !compose_ready(app) });
```

Give each control a distinct positive ID below `ELEM_ROWS` and handle its ID in `activate_control()` in `main.c`. The same declarations run for drawing, hit testing and feedback, so keep them side-effect free. Omit hidden controls; disabled controls paint but cannot activate. Modal declarations block underlying controls. Titles are borrowed only during the call. `views.h` composes the screens; `ui.h` and `ui.c` provide app-independent controls, semantic label styles and a bounded text cache shared across panes. Editing, IME and draft persistence remain application responsibilities.

### FLOOR history retention

FLOOR marks an inactive Pi session or managed goal **Expiring** after 20 days.
The date shown in the list and conversation is the earliest permanent deletion
date, 10 days after marking. To protect it, open the conversation's **More**
menu (the order button on a managed timeline) and choose **Keep Forever**.
This applies to all agents in the goal. Wait for confirmation before disconnecting.
**Stop Keeping Forever** returns it to normal retention with no old deadline.
New activity, including a direct Pi write, clears the warning; reading does not.
Only FLOOR deletes history. Offline clients reconcile on their next successful sync.

## Builds and standalone previews

On a connected client, tap the header circle (current), static green arrows (connecting or syncing), triangle (degraded) or stop sign (sync unavailable) for **Sync Status**. HELM automatically checks NOC for changes. Times show this device’s last successful check during this run, not how old the newest item is. Tap YouTube to distinguish the device’s catalog from REC’s last provider check. Expand Offline content, Downloads or Outbox for local progress. These disclosures never request a provider check or submit sends. Done or Escape returns to the same screen.

HELM allows 30 seconds for ordinary NOC requests and 45 seconds for photo uploads. FLOOR polls `GET /api/sync?once=1` so a complete snapshot or replay finishes immediately rather than waiting for the deadline. An interrupted response is not a successful sync.

**Standalone previews are synthetic.** The iOS IPA has an opt-in native NOC profile; the NOC-hosted WASM build attaches to the regular NOC at `/`. Both compile the same SDL client and C NOC worker. The release contract and remaining work are in [SPEC.md](docs/SPEC.md).

## Build and check

Keep imported libraries as pinned Git submodules under `source/deps/`. Clone with `--recurse-submodules`, or run this from the HELM checkout after pulling changes:

```sh
git submodule update --init --recursive
```

- `stb` supplies `stb_image.h` for media decoding and `stb_truetype.h` for icon rasterization on all targets. The shared renderer uses Font Awesome 7 Free Solid and Regular outlines (Fonticons, Inc.; see `source/shared/LICENSE-Font-Awesome.txt`), extracted with `stbtt_GetCodepointShape`. `source/shared/*_paths.h` stores paths only. `icons.h` assigns logical sizes. Unchecked boxes use Regular Square, critical sync uses Solid Octagon and both warnings share Triangle Exclamation. Masks are baked at drawable density (up to 4×), cached per renderer and tinted for each theme. Rounded surfaces reuse quadrants of Circle. No installed fonts, downloads or Objective-C runtime are needed for icons.
- The four original room illustrations share a 2×–4× atlas sized for the largest live card at the current display density, with a fallback for smaller texture limits. A zoom that outgrows the atlas can reuse one higher-resolution rendering of the selected room at its frozen animation phase.
- `cJSON` v1.7.19 supplies WASM's JSON implementation. Linux and iOS use the system and AltivecCore libraries respectively.
- `SDL2_gfx` v1.0.4 supplies the shared FLOOR charts. Host and WASM use the submodule; iOS and Mac use the matching Altivec archives.

The WASM SQLite amalgamation is a checksum-verified build input under `build/`. iOS does not download or compile SDL.

On Linux with Clang and the SDL2, SQLite, PangoCairo, libcurl and cJSON development headers, plus FFmpeg with libx264 for synthetic media fixtures:

```sh
make -j4 test analyze
make demo
build/refainery-preview --preview-db build/local-fixture.sqlite
```

Disconnected desktop and browser previews use an in-memory SQLite database by default; `--preview-db` makes an isolated desktop fixture persistent. iOS uses a database in the preview app’s own sandbox. The preview seeds 120 lists per module and over 12,000 timeline rows per module at startup. There is no pagination UI: row counts come from COUNT(*) immediately and the renderer refetches only a bounded window of visible cells (indexed OFFSET/LIMIT), UITableView-style. Visible-row drawing and the bounded texture cache do not grow with the database. The scroll physics, clipping and indicator live in a domain-free `listview` core driven by a small prepared-row interface (count, row height, row draw). The UI prepares its bounded SQLite window before drawing, and outgoing transitions retain their own visible row slice. `build/listview-test` and `build/screen-rows-test` exercise those two boundaries separately. Tests include a deep window query with no table scan or sort, cursor rollback, restart, and duplicate operations. `make test` also renders home and chat to BMP under `build/`.

In narrow windows, HELM shows one screen at a time. At 720 window units of width, the Home → List → Detail path opens side by side, with a separate vertical scroll position for each pane. Drag the strip horizontally, swipe on a trackpad, or use Shift + wheel when it overflows. On desktop/browser, **1 / 2** open MESS / FLOOR, **Enter** opens the first visible list item, **Esc** goes back, and **Left / Right** pan the strip when not editing.

In **MESS**, select an account’s Inbox to jump directly to its messages, or **Mailboxes** to browse every account and folder. Shortcuts require exactly one Inbox role in the synced account catalog. Mail counts reflect unread placements across the full mirrored folder, not just downloaded pages. Zero and unavailable counts are hidden. Opening a message does not mark it read. The pinned toolbar on writable pimdir mail offers **Delete** (confirm a move to Trash), **Archive**, **Reply**, **Forward**, and **Read / Unread**. Archive and Trash require unique, different destination mailboxes. The reader stays available offline; actions require NOC. Reply and Forward have separate local drafts. Switch between To, Subject and Body, then Review. Check the actual sender, recipients, subject, original quote and any forwarded attachments before choosing Queue. Edit invalidates the review. Queue acceptance is not delivery; if the outcome is uncertain, check the MESS outbox before doing anything else.

Tap a timeline preview to read its full stored text. Use **Prev / Next**, swipe vertically, scroll the wheel, or press **Page Up / Page Down**. **Quote** opens reply context. **Close** or **Esc** returns to the timeline. On FLOOR, choose **New Goal** or press **A**. A new goal accepts up to 65,536 UTF-8 bytes; the smaller message and reply limits are unchanged. Select the agent, priority, time limit and thinking levels for the agent and its possible workers. Use **Next** / **Previous** on short screens. With the editor closed, use arrows and Return for settings and Tab to edit. **Cancel** keeps the draft and choices; **Submit Goal** saves the exact request for retries and clears the draft. A fresh goal uses the server default agent, User Initiated priority, unlimited time and configured thinking levels. The catalog updates automatically for the next opening. Inside an existing goal, **Agents** switches transcripts. **View** changes transcript detail; Activity and Thinking also show available timestamped child output from the local cache. **Stats** opens an interactive dashboard. **More** contains ordering and available session actions. In an editable composer, use arrows, Shift-selection, Home/End, standard clipboard shortcuts and Shift+Return for a newline. In MESS, tap a photo to enlarge it and tap again or press Escape to close. Tap the rounded field or press Tab to compose. Return inserts a newline; tap the paper plane or use Ctrl/Command+Return to send. In MESS, wrapping expands the field and stacks Stamps above Photo below Send; Mark as Read stays on the left. Where photo sending is enabled, Photo lets you pick one still JPEG, PNG or HEIC up to 8 MiB. Preview it, remove it, or press Send to queue it. Stamps opens stickers and emoji where supported. A selected photo or standalone sticker sends alone; × clears it without losing the text draft. Tap the conversation on iPhone to dismiss the keyboard. FLOOR keeps Steer labeled separately. In MESS and FLOOR, new messages slide up when you're following the latest messages. A muted bubble with an hourglass is waiting to send; it slides right when accepted. Tap a red failed bubble or its warning triangle for Retry, Delete (local only), or Cancel. Unknown outcomes cannot be retried or deleted. In MESS, accepted means accepted by Matrix, not read by the recipient.

In a connected FLOOR transcript, use **Tier** (`T`, then `1`–`4`) for Goal & reports, Conversation, Activity or Thinking. Goal & reports applies to managed sessions. New transcripts start at Conversation; older cached tier-1 transcripts retain their tier until changed. A tier switch replaces that session’s cached view only after the new first page succeeds. **Oldest first / Newest first** (`O`) toggles local message order without changing the session-list sort. **Stats** (`S`) requests a fresh summary; use Prev/Next on shorter screens and Escape to close.

On iOS HELM uses Core Text and native UIKit editors. To check the status bar, switch between After Hours and Cleanroom, open and dismiss the keyboard, then background and reopen HELM. The header should stay below the bar and fill the width. On iOS 7 and later, expect light status text in After Hours and dark text in Cleanroom, including after restoring the saved theme. On iOS 6 the black system bar keeps its original style. **Now Playing** hides the status bar and uses the full height until dismissal. Verify that Done restores the bar and tap positions even when playback continues.

On iOS, automatic and requested downloads can use **any network, including cellular**, even with an older Wi-Fi-only profile. They continue while the app is hidden whenever iOS allows execution. Storage limits and retry rules still apply. Browser podcast downloads also use any network; browser background scheduling is unchanged.

Connected iOS sessions request a finite background task and register for legacy 600-second VoIP keep-alives in addition to normal background audio. This is best effort, not continuous execution: the OS may deny a task, suspend HELM or omit wakes. On expiry HELM ends the task and waits for another wake. A cold background launch waits for activation before accessing the account or starting graphics. To check without audio, lock the device and look for `HELM background:` registration, task, expiry and wake messages in the system log.

Both Apple previews default to the prebuilt `ghcr.io/jeffreybergier/altivec-intelligence:latest` image. They link its SDL2 and SDL2_gfx archives; no local Altivec build or private SDL build is needed. iOS benchmarks and guest builds use the same phone libraries. Pull before building to refresh a cached `latest` tag. For testing another compatible image, set `ALTIVEC_IMAGE`.

For the iOS IPA, seed the project's SDK volume once from the archives in
`~/.altivec/.altivec-sdk` (same flow as the other Altivec apps), then build:

```sh
podman compose pull ios-preview
podman compose --profile tools run --rm -e ALTIVEC_SDK_ARCHIVE_DIR=/root/.altivec-sdk altivec-sdk install
podman compose run --rm ios-preview
```

The output is `build/ios-preview/refAInery.ipa`: a fat ARMv7 (iOS 5.0) + ARM64 (iOS 7.0) binary built with the iOS 8.4 SDK and AltivecCore SQLite. Install only on the approved disposable iOS test VM and launch from the icon or `uiopen refainery-foundry-preview://`. HELM ships the SDL and gfx notices in the app. The boot log identifies the linked SDL version and application class (`RFMediaApplication` for media builds). Video uses AVFoundation only; if unavailable, playback is unsupported and non-video workflows remain accessible.

```sh
podman compose run --rm wasm-preview
sh scripts/analyze_wasm_preview.sh
```

WASM builds from its own checksum-verified SQLite source archive, independently of the Apple image. NOC hosts `/` with the cross-origin isolation headers the worker needs. The browser adapter uses PAT-backed sign-in on the protected listener and no PAT on the dedicated loopback listener. Both have the same access. `/api/context` supplies a cache scope only; media sync authenticates directly with the catalog. Offline work remains scoped to the original identity. The following test drives the SDL MESS workflow through both listeners with synthetic data and no deployed service or credentials:

```sh
node --test source/tests/browser-mess.test.mjs
node --test source/tests/noc_browser_test.mjs
```

For the browser-free media component checks and adapter ownership review, see [Media parity checks](docs/MEDIA-PARITY.md).

**REC** shows unread News articles, unplayed Podcasts and the number of unique YouTube videos playable on this device. A video listed in multiple playlists counts once. Mark either direction for a whole collection from its bottom toolbar. **Storage** separates device and server downloads; removing audio or video keeps the underlying subscriptions, notes and playback progress.

**Now Playing** is shared by videos and podcasts. The shortcut between sync and appearance shows ▶ during playback and ⏸ while paused. It returns to the player without changing playback and stays visible for one hour after playback stops advancing. Done dismisses without clearing a paused queue. REC → Now Playing remains available afterward. Up Next automatically lists unread episodes from active subscriptions, oldest first. Starting from a playlist or show takes a device-local snapshot at the selected item. Later library edits do not rearrange playback. For all media up to and including eight minutes, the two arrows move between entries (Previous restarts after five seconds). Longer items instead show 30-second rewind and 60-second forward. Tap the rate next to Play for a speed menu. Only long items strictly between 10% and 90% resume across devices; the current paused session keeps its position regardless.

For the isolated Chromium acceptance suite, requirement links and evidence reports, see [HELM system tests](docs/SYSTEM-TESTS.md). Its instrumented `build/wasm-system/` is test-only. With sibling REC and NOC checkouts, `node --test source/tests/system/media-transfer.test.mjs` checks explicit transfer through the real REC child and NOC and exercises the shared player in Chromium with an FFmpeg-generated silent video.

NOC loads `build/noc-helm/` at startup. Update the NOC checkout and the HELM bundle together: the loader requires the full bundle, including the four `media-*.mjs` modules for REC downloads and playback. To update `/`, stage a copy of the tested `build/wasm-preview/` directory there and restart NOC when idle. For a synthetic standalone preview, open the explicit `index.html` path, not `/`.

## Native Mac preview

The Mac preview uses the same published Altivec image as iOS.
The SDK installer above also seeds the Mac OS X 10.5 and macOS 11.3 SDKs.
Use the same `COMPOSE_PROJECT_NAME` for installation and builds.

```sh
podman compose pull mac-preview
podman compose run --rm mac-preview
podman compose run --rm --entrypoint python3 mac-preview source/Mac/tests/check.py
# Also build a native AppKit probe, to run in a logged-in Mac GUI session:
podman compose run --rm mac-preview TEXT_TEST=1 release
```

`build/apple/macOS/release/refAInery/refAInery.zip` contains one `refAInery.app`
with PPC and i386 (10.4), x86_64 (10.9) and arm64 (11.0) slices. AppKit measures
and draws system fonts into the shared SDL texture cache. The test executable is
`build/apple/macOS/release/text-test/text-test`. Check both the text probe and
Finder launch on Tiger; open MESS, resize through the pane breakpoints, and
check wrapped text, Japanese glyphs, text entry and navigation.

Finder opens the synthetic in-memory preview. The executable also accepts
`--preview-db PATH`, `--snapshot PATH` and `--snapshot-chat PATH`. Only an
explicit `--connect` reads `~/Library/Application Support/refAInery/HELM/noc.profile`
using the native fixture loader (owner-only `0600`, HTTPS origin and PAT on
separate newline-terminated lines). Use isolated test credentials only: this is
a plaintext fixture, **not** Keychain sign-in, and connected commands are real.
Missing or invalid profiles fail closed. This preview does not include the iOS
media player, a Mac playback backend or QuickTime.

## Frame pacing and diagnostics

Tune both platforms in [`source/shared/motion.h`](source/shared/motion.h). It groups scrolling physics, standalone fades, presentation and navigation, ambient factory motion, and interaction feedback. Durations are in milliseconds; `RF_PHASES(ms)` rounds to the nearest 60 Hz step for discrete artwork. Modal dimming follows the panel's position, not a separate fade. The player controls use one reversible fade so tapping mid-animation doesn't jump.

HELM draws on demand: input, data, or a short-lived animation can make a frame dirty. An unchanged screen submits no frames. Native builds wait for SDL events or a UI deadline when idle and request VSync for active rendering. The pinned iOS SDL still pumps events internally while waiting. The browser keeps its animation callback but skips drawing and presenting when clean.

For a diagnostic IPA, run `podman compose run --rm -e HELM_TRACE_FRAMES=1 ios-preview`. Compare the draw/present counters in `Documents/rf-boot.log` when entering idle and just before the next redraw. Normal builds omit the frame trace.

### Physical iPhone 5: tap latency, skipped slides and scroll hitches

On the designated test phone only, `bash scripts/bench_kuromame.sh 3` builds a separate offline HELMbench IPA, installs it via `appinst`, runs three automated journeys and saves traces plus JSON under `build/kuromame/`. No profile, token or live data. Read [the benchmark guide](docs/kuromame.md) for controls, metric definitions, and how to add another screen. `make bench-rec` smoke-tests the journey on the host, not the phone.

### Repeatable rendering workload

`make bench` runs the seeded MESS journey with SDL's dummy video driver. For a windowed iOS 6 run, build `podman compose run --rm -e HELM_BENCHMARK=1 ios-preview`, install the IPA in the designated headful VM, and launch it **without** a NOC profile. Do not interact during the run: it opens MESS and the 12,000-row fixture conversation, jumps into older history, scrolls, returns to the list, and goes idle. The workload checks that the settled idle windows submit no frames.

Export `Documents/rf-boot.log` and run `python3 scripts/summarize_benchmark.py BEFORE.log AFTER.log`. The report separates main-thread work before present, active present spacing, scripted input-to-first-present latency, window-query time, and text cache misses that require baking. Compare repeated runs with the same flags and VM configuration. These are regression measurements, not physical iPhone frame rates. Run the isolated NOC fixture separately for worker-triggered updates and artwork.

## Connect on iOS

On first launch enter your HTTPS NOC origin (for example `https://noc.example.com:8443`) and paste a personal access token. **Connect** checks NOC before saving the server and token as one Internet Password in the unlocked, device-only Keychain. Later launches can open the saved cache offline.

Tap the sync icon → **Account** to replace the token or sign out. Sign out before changing servers. Signing out deletes the Keychain item, not local caches or pending sends. A different token selects a separate cache; settle pending work before rotating. The normal IPA does not read or remove old `noc.profile` files. Discard legacy test containers and revoke their tokens.

## Reading positions in chat

**Seen** on the left marks your confirmed position. Opening a chat never moves
it. A MESS **Read** flag on the right marks the other person's reported
position. In groups, tap a divider with names or `+N` to see all readers at
that message. A missing flag does not mean unread. Older FLOOR marks may lack
an exact position. **In context** applies only to the indicated steering or
wrap-up instruction and confirms preparation for a model request, not a reply.

## File-based fixtures on the disposable VM

Only use `podman compose run --rm -e HELM_FILE_FIXTURE=1 ios-preview` for the following legacy test flow. This replaces the normal IPA with a fixture build that bypasses Keychain but includes the same media
and podcast code and resources. Rebuild without the flag afterward.

Launch once without a profile to create `Library/Application Support/refAInery/FoundryPreview/` in the app's data container. For an opt-in run, provision a new `noc.profile` there, owned by `mobile` and mode `0600`, with two newline-terminated lines: the HTTPS origin (no path) and the PAT. Supply the PAT via standard input or another private provisioning channel, never a shell command argument, URL, build input, source, or log. This test provisioning file is plaintext; use a dedicated disposable PAT and discard the VM when done. Restart the app to change profiles. The origin plus credential select a distinct cache; token rotation deliberately opens a new cache. The IPA uses the Altivec CA bundle by default.

**Connected clients can perform real actions.** Native profiles (including existing two-line profiles) and both browser listeners use server authorization and per-target capabilities. The old optional `mess-text` line is accepted but unnecessary. The browser verifies `/api/context` before opening the cache. A different browser, origin or authenticated identity has a separate cache.

The WASM adapter requests persistent storage and mirrors SQLite files in IndexedDB, including history, media, drafts, reading anchors and pending sends. On reload it restores the local files before starting incremental sync. One active tab per scope owns the database. Use a secure context (HTTPS or loopback) with Web Locks and IndexedDB. Private sessions, eviction and clearing site data can remove local state. Storage errors block sends rather than silently falling back to a temporary database.

For fixture testing, start `scripts/noc_fixture.mjs` as shown in `scripts/test_noc_fixture.sh`: Node runs the real NOC HTTPS handler with synthetic backends on host loopback. Forward only that port to the guest via SSH reverse forwarding and add the fixture CA as `fixture-ca.pem` alongside the profile. Only loopback profiles use the explicit fixture CA. The host-only trusted-local NOC port 8000 is not used. To test deployed HTTPS, use a separate profile and dedicated VM PAT for read checks only, with the public NOC origin and built-in CA bundle; the fixture must never forward to deployment.

```sh
make -j4 test analyze
bash scripts/test_noc_fixture.sh   # requires sibling NOC and MESS checkouts
```

The Compose iOS build also produces standalone fat ARMv7+ARM64 `noc-probe` and `noc-sync-test` binaries outside the IPA. Copy them and the public fixture certificate to the guest. Both read the PAT on standard input: `noc-probe ORIGIN CA`, or `noc-sync-test ORIGIN CA DB MODE` with `online`, `resume`, `reset`, `offline`, `send`, `reconcile`, `floor-write`, or `floor-compose`. Use only fixture modes for write tests. The fixture slow-ACK switch delays the response after the MESS ledger records its effect.

## Still to do before real use

- Large-cache memory and quota testing; MESS live invalidation and richer projections.
- Mobile IME and full-body reader acceptance on both targets. Timeline rows remain bounded excerpts; previously truncated cache entries need a new fetch to recover missing text.
- Actual iOS 5.0 execution, and frame-time/memory measurements on authorized physical hardware while receiving realistic live updates. No frame-rate claim follows from running under QEMU.

The compiler and Clang analyzer gate the client translation units, not the prebuilt SDL or SQLite implementations.
