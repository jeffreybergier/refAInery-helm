# refAInery SDL client — first release

The product is one mobile-first SDL2 client in portable C: home → module list → detail, with a plain-text composer. MESS opens a [destination menu](../spec/SPEC-mess-menus.md). All Chats, LINE and Messages select a conversation list without a second filter bar. Chats send plain text and render rich message parts and artwork. Each uniquely discovered inbox opens paged messages directly. Mailboxes retains accounts → mailboxes → paged messages → shared document reader via NOC. Back retraces the actual path to MESS, then Home. Mail does not use Matrix rooms, markers or send operations. Opening mail does not acknowledge it, and HTML-only or truncated content is identified rather than rendered as complete. On local pimdir accounts, Thread opens the server’s ordered conversation in the same reader. Previous and Next select one native mailbox/message placement at a time. Message returns to the original placement; no triage or composition is available while viewing the thread. The pinned write controls require a local pimdir account. Read/Unread changes only the selected placement; Archive and confirmed Delete use unique archive/trash roles. Accepted triage overlays only the affected page and message for up to three minutes while the catalog refreshes; it never rewrites immutable pages. Reply and Forward store separate device-local drafts keyed by account, mailbox, message and mode. The compact editor supports To, Subject and Body (3,000 editable UTF-8 bytes per field, subject and addresses subject to tighter service limits). Forward and long reply quotes are included separately within MESS’s 10,000-byte body limit. A review shows the canonical envelope, attachment list and body before Queue. No token persistence or automatic send retry. Queue acceptance is not delivery. Both clients use profile-local SQLite first. The worker checks the MESS catalog every minute, fills missing envelope pages and batches doc-v1 body reads even outside Mail. MESS sets rolling windows (default all mirrored metadata, 24 months of bodies). Historical pages beyond the metadata window load on request. Cache limits outside the windows are 500 extra pages and 256 MiB of body data by insertion order. Committed pages survive interrupted downloads; cold misses and remote-only accounts can still use explicit NOC reads. No attachment prefetch. Remaining RF-SW-HELM-006 functionality belongs in HELM. FLOOR opens sessions and transcripts, submits goals, and replies where the session allows it. iOS and WASM are equal production targets. HELM is the sole application UI at the NOC root. See `browser.md` for fragment links and verification work. Use one shared C UI, SQLite schema, synchronization engine and command path. No separate HTML workflows. Only transport, persistence, input, rendering backends and lifecycle may differ. Exercise both targets before declaring parity.

## FLOOR collections

FLOOR opens a Podcasts-style menu: In Progress (clock), Managed Sessions (atom), Pi Sessions (terminal), All Sessions (list). In Progress lists and counts managed goals that are active (queued, starting, running, waiting or cancelling) or unread. Blocked, interrupted, cancelled, completed and failed goals remain only while the root or any subagent is unread. Mark All Read therefore leaves active goals in the collection. Pi sessions never qualify. Managed and Pi show unread counts; All and zero counts have no badge. Count a group only once, including when multiple children are unread. Only the menu gets icons. Each collection opens the existing session rows. Back returns from a session to its list, then the menu. The [fragment's scope parameter](browser.md) preserves this collection through reload and history traversal, including when an open goal no longer belongs to the list. Unscoped object links default to All Sessions.

The single-row toolbar contains Mark All Read, View, a circular Find (magnifying glass) button and the accent-filled New Goal (+) button at the far right. View opens one menu with independent Sort Order (Newest First / Oldest First) and Show (All / Unread Only) sections. Find replaces the bar with a search field, Clear and Done. Mark All Read requires confirmation and applies across FLOOR, including hidden sessions and subagents.

In all FLOOR lists, show a compact rounded status button only when a managed goal has an available action. Its 44-unit touch target opens a pane-local sheet; tapping elsewhere still opens the conversation. Pi statuses use plain text. Offer Mark as Read for unread groups or Mark as Unread for fully read managed roots, including inactive outcomes. Neither requires confirmation. Mark as Unread restores the goal to In Progress without changing subagent receipts, the root's reading position or timestamp, execution status, or retention. Offer Wrap Up only with live root permission and Cancel Goal only for a cancellable root or queued request. Cancel Goal opens a destructive confirmation. A pending cancellation reads Cancelling and has no execution commands. Revalidate the selected request and list cursor before dispatch. Goal reads use the observed sync cursor and existing per-session receipts for all unread members, independent of search filters. Never acknowledge a newer revision or retry a stale selection automatically.

Serialize FLOOR receipt actions (including confirmed Mark All Read) in submission order. Up to 32 receipts may wait in memory behind the active action; report overflow or unconfirmed changes. Preserve each goal's original cursor across unrelated updates and let NOC validate it against that goal. Do not queue execution commands or silently substitute a newer cursor.

## Incoming mail attachments

The message reader lists MIME parts, including inline parts. It caches metadata by native placement, not file contents. Selecting a file requests only that part through NOC (25 MiB maximum). JPEG and PNG up to 5 MiB use the chat photo modal. Mail independently bounds decoder memory and downsamples to a 2048-pixel longest edge as needed; chat limits are unchanged. Pinch or use the mouse wheel to zoom, drag to pan, and choose Fit to reset. Done closes at any scale. At fit, tap the image or swipe down to dismiss.

Text detection uses the bytes, not a filename or MIME allowlist. UTF-8 and BOM-marked UTF-16 files up to 512 KiB are shown literally in the shared reader, in bounded pages for long files. Markup never executes. See `refAInery-spec/requirements/SPEC-mail-attachment-preview.md`.

Larger images and text, images that cannot fit decoder or display memory, and other document formats use the original bytes from the same authorized request. Mac opens a private file with the default application. iOS presents the system preview, then offers Open In only when preview is unavailable. WASM requests a browser download; if user activation has expired, tap the attachment again to download without fetching twice. No new viewer or plugin is required. Denials, files above 25 MiB, detected image corruption, and blocked executable or shortcut types do not trigger fallback. Native staging uses private, non-executable files. iOS removes the file when interaction finishes; startup reclaims abandoned files after a 24-hour grace period, including files opened by another Mac app. See `refAInery-spec/requirements/SPEC-mail-attachment-handoff.md`.

## Capability map

| Capability | Contract | Depends on |
|---|---|---|
| `client-store` | SQLite projections, immediate row counts with bounded virtualized windows, durable outbox, atomic cursors | — |
| `client-viewport` | Themeable SDL navigation and bounded visible-row rendering | `client-store` |
| `client-listview` | Generic virtualized list core: scroll physics, indicator and window dispatch behind a data-model vtable | `client-viewport` |
| `client-sync` | NOC reads and mutations, worker-side artwork fetch/decode with bounded handoff rings, with status reconciliation after reconnect | `client-store` |
| `client-native` | Altivec SDL2 + AltivecCore libcurl/SQLite; fat iOS deployment target (ARMv7 / iOS 5.0, ARM64 / iOS 7.0) | `client-viewport`, `client-sync` |
| `client-web` | NOC-hosted WASM, browser Fetch and persistent SQLite off the render loop | `client-viewport`, `client-sync` |

## Invariants

- A view is populated only from committed SQLite state. Network results are staged transactionally. FLOOR applies a change and its resume cursor together; MESS invalidation refreshes window reads. The render loop performs no network I/O, JSON parsing, or media decoding; reads are small index-local window fetches on the UI thread.
- At connected startup, do not open modules or dispatch until required cache migrations succeed. An unindexed REC cache gets a progress presentation first; a schema failure allows retry without clearing data. See [REC cache upgrades](rec-upgrade.md).
- Commit the outbox entry before dispatch. Persist operation identity, target, provider/account where needed, exact text, and status. A failed commit does not clear the draft. Unknown delivery must not become a second operation. An ad-hoc FLOOR prompt has no resume key; after an interrupted attempt it remains unknown without automatic replay. Preserve canonical server receipt states; local pending does not imply delivery. Scope on-disk data to the authenticated identity; never put a PAT in the projection database or build artifacts.
- RF-SW-HELM-020: drawing list cells consumes prepared data only. FLOOR sessions, mail envelopes and the REC subscription menu reuse their projections. MESS projects the most urgent outstanding send from the previous day in the conversation query. Connected Chats and REC articles count and fill on opening or rebuilding, then prefetch up to 64 rows on a dedicated read-only SQLite connection. A single pending page bounds memory independently of history. Adjacent article pages seek by timestamp and identity in either direction; disconnected jumps use an offset. Drop superseded results by generation. Defer nonessential list refresh through drag, momentum and wheel bursts. If a committed REC change prevents paging past the prepared window, the reader can replace the count and window together without stopping motion. If a loader cannot start, retain synchronous paging on window misses for availability. Timeline and document readers have separate preparation paths. A transition retains a bounded copy of the outgoing visible rows, independent of the incoming window. Avoid re-layout/rendering of unchanged rows. Exercise mixed-script text and IME input on both targets before release.
- The worker retains compressed assets in profile-scoped SQLite. Received stickers, inline emoji and REC YouTube artwork prefetch into one 512 MiB visual LRU. Publish unique video and playlist artwork IDs with a validated catalog, including while Home is visible. The media worker fills missing artwork independently of MESS, behind visible requests and explicit transfers, without acquiring videos or sending viewing events. Cache hits work offline under the saved profile grant; rejected access hides them. Replay preserves deferred retries and eviction markers. Only explicit demand refills evicted bytes. Sync Status distinguishes cached, pending and retrying artwork. HELM automatically downloads available standalone chat photos less than 60 days old, including already-synced messages and history backfill. These [recent photos](SPEC-recent-chat-photos.md) have no aggregate size limit. At 60 days from the message timestamp, prefetch and retries stop, cached photos join the 2 GiB historical LRU without redownloading, and misses load on demand. These are payload limits, not filesystem reservations. A cache overflow trims to 90%. MESS automatically imports owned LINE sticker and emoji packs. HELM stages authorized manifests and compressed artwork in the background while connected, using one catalog per verified account rather than one per room. Authorized cached LINE pack assets are pinned outside both budgets and survive a media clear. The eligible LINE picker shows provisioning progress and can open synced packs offline; sending remains explicit.
- Use [chat display renditions](SPEC-chat-renditions.md) for MESS images, stickers and inline emoji. Validate the entire frame before counting it as cached. Retire an image after four image-specific failures, not after connectivity, authorization or local storage errors. Report unavailable items separately from retries.
- Rendering limits are 4 MiB for one decoded RGBA result, 4 MiB for picker textures, and 4 MiB of cached text. Chat uses 24 preview slots with a normal 4 MiB budget. The worker fits photos and stickers to a 384-pixel long edge and inline emoji to 128 pixels. For tall windows, allow the visible set’s combined preview bounds (at most 13.5 MiB), counting hits and misses together to prevent repeated eviction. A separate single 4 MiB viewer slot uses the same authorized compressed bytes at full display resolution, never replacing a bubble. These are not process memory limits. Reject oversized source dimensions before allocating output; a source without a suitably sized derivative can fall back to text. Drop cached textures on SDL memory pressure.
- MESS artwork and rich parts stay off the render loop: a dedicated, signaled worker reads cached chat photos and stickers through its own SQLite connection and decodes them without waiting for network sync. Misses, incompatible bytes, legacy GIFs and unavailable worker resources use the ordinary authorized sync path. Deduplicate queued, in-flight and ready requests. Bound ready buffers to three local decodes and one sync result with the existing byte and pixel caps; the render loop only reaps ready buffers into a bounded LRU texture cache and touches textures on the main thread. Message parts are serialized once at history-commit time into a flat, NUL-free, length-prefixed stream stored in SQLite, so views decode it linearly instead of parsing JSON. Opening a detail window prioritizes the visible window's artwork from disk or NOC; duplicate and overflowing requests are dropped rather than queued. The compose LINE pack picker previews pack-asset media through the same bounded worker pipeline (a "pack:"-prefixed media key builds the /api/mess/line-packs/media fetch), decoding visible rows and reaping decoded buffers into a separate bounded LRU texture cache, so picker browsing never evicts conversation artwork.
- The default art direction is oxidized brass, old enamel, and soot, with readable text, conventional controls and minimal motion in dense screens. Theme tokens and ornamental rendering are separate from app state. Keep all workflows usable independently of color.
- Use Altivec conventions, warning-as-error Clang builds and zero Clang Static Analyzer findings. Both target builds and the packaged SDL code must meet the agreed warning policy. The iOS 6 VM proves runtime behavior, not iOS 5 compatibility or real-device performance.

## Shared document reader (RF-SW-HELM-DOC-001 through 013)

MESS, FLOOR, Mail and REC use the same portable C reader. The worker owns
doc-v1 validation and publication. Use only complete, ready rf-md-1 slots
for Markdown. Keep structured parts in order and look up grouped FLOOR
cards by their originating session and tier. Legacy text is literal, not
an invitation to interpret markup. Editors, pending sends, quotes and
list previews remain plain text. Opening a document does not mark it read.

- **001–004:** Pinned MD4C callbacks populate owned blocks, styled spans
  and plain copy text. See `source/deps/md4c/README.md` for provenance
  and local changes. Measure with the target backend and wrap at grapheme
  boundaries. Preserve list markers and quote depth in narrow columns.
- **005–007:** Code preserves whitespace. Each wide code block and table
  has its own horizontal offset. The surrounding pane scrolls vertically.
  Show up to eight document rows in Chats and four in FLOOR. Read more
  opens the full selection without replacing the underlying timeline.
  Mail and REC use the document layout directly in their readers.
- **008–011:** Delay single activation to distinguish double-tap copy of
  the complete logical block from opening a link or expanding a card.
  Drags cancel activation. Display clipboard success or failure. Only
  validated external HTTP(S) links may be handed off. Never fetch a
  prose image URL. REC additionally requires a declared asset for the
  current item and reference. Keep alternative text when art is missing.
- **012–013:** Anchor reflow to content, rebuild hit geometry and reserve
  bounded artwork slots. Paint visible rows, not a document-sized texture.
  For a 2 MiB input ceiling allow at most 32,768 blocks and 131,072 each
  of spans and runs (compact: 256 and 1,024 respectively). Expose a
  fallback on failure; do not copy a truncated preview as a full block.

Run `make test analyze` with the sibling spec fixtures available. See
`source/tests/document_test.c`, `render_loop_test.c`, `rec_view_test.c`
and `system/document.test.mjs` for RF-SW-TEST-HELM-DOC coverage. Before
release, record target time and memory budgets, exercise repeated opens
and reflows over long histories on iOS 6 and Chromium, and verify actual
clipboard permissions, external handoff and media revocation on device.

## BUNK V1

An eligible authenticated profile opens a fresh **Contacts** / **Calendar**
menu. Both readers query the last complete local SQLite replica. The BUNK
worker syncs independently of navigation and calendar visibility. Its window
is 12 civil months back through 24 months ahead, inclusive, in the display
zone. A same-zone window roll uses the committed cursor for a delta. Changed
coverage discards any in-progress continuation, and a display-zone change
requests a full refresh to recompute timed fields. Publish rows, coverage and
the final cursor together, including on an empty rollover delta. Expire only
occurrences outside the new window, and only when that publication succeeds.
Contact field copying and local calendar preferences do not send anything to
the provider. BUNK is not a thread, composer or outbox target.

Calendar shows the [continuous agenda](../spec/SPEC-calendar-agenda.md) for
all visible calendars in the replica. The selected date anchors the list; it
does not filter it. A tap scrolls to that date, and scrolling the list moves
the highlight and displayed month. Skip empty dates unless explicitly
selected. Keep the grid height stable across month changes and the last
section reachable at the top. Calendar scrolling replaces the current URL
rather than adding browser history entries.

On compact displays, push Contacts, Calendar and their details on the shared navigation stack. Start the slide when the destination is ready to draw. Back slides the parent into place at its saved scroll position without retaining an outgoing private snapshot. Exiting BUNK to Home still clears private content immediately.

Preferences belong to the local profile. Known denial hides the readers'
private data and invalidates the replica; retry can restore the same profile's
preferences but a different profile must not inherit them. A transient
transport failure retains the last complete copy for offline reading.

Host `make test` includes the BUNK view, sync, civil-date and artwork checks.
`make test-bunk-e2e` is opt-in: it runs the real provider tools against a
disposable PIM fixture and isolated loopback NOC with generated credentials.
See [browser evidence](bunk-browser.md) and [artwork checks](bunk-art.md);
host checks do not establish target acceptance.

## List cells (RF-SW-HELM-019)

Use `source/shared/cell.h` for whole-row presentation. `RFListView` still owns scrolling, clipping and viewport math. Choose a style for the content, not the module:

- **Standard** centers a title vertically, with optional count and accessory. Use for MESS destinations, accounts, mailboxes, REC collections and healthy feeds, choices and Older messages. Actions do not have disclosure chevrons.
- **Subtitle** adds one description. Use for read-only restrictions, agents, packs, failed feeds and articles.
- **Summary** independently reserves trailing space on each line for a date and optional service or status. Use for chats, sessions and mail envelopes. A missing value returns that space to the text. FLOOR session titles use the full first line. The second line shows local activity time (Today, Yesterday or a full date, with hours and minutes) and, for managed sessions, the root agent when known. Align the job status or Pi at the right. Omit unavailable metadata; expiration warnings replace the left metadata. Do not show transcript excerpts or working directories.

Rows are 60 logical units high except in height-constrained popovers. An image slot shifts the text inset from 16 to 64. Unread uses a bold 17-unit title, tinted background and a 4-unit stripe flush with the pane’s left edge, inset 2 units at top and bottom. Only rows with an image or marker slot show an unread dot. FLOOR session rows omit the image slot and use the 16-unit text inset. A trailing stripe marks the open destination in a visible parent pane, independently of unread state. Themes change colors, not geometry. Keep rich timelines, reader documents, action sheets, grids, dashboards and Home artwork independent.

## Chat download scheduling

[Persistent 384-pixel thumbnails](SPEC-photo-thumbnails.md) share the parent payload’s retention, LRU timestamp and byte budget. Generate opaque JPEG or lossless alpha-preserving RLE TGA in HELM, not on the server. Prefer the derivative for bubbles only, never the viewer. Migration and repair work offline.

Local photo loads take priority over network work by running independently. Never issue HTTP from the local decoder. Keep the same source generation for viewer and preview; recheck it before upload. Report up to 32 successful local loads per launch in the boot log, distinguishing preview/viewer and elapsed milliseconds for queueing, cache access, decoding, resizing, handoff, grant check and SDL upload submission. Do not log room, message, asset or account identifiers.

Visible requests take precedence. Among eligible background downloads, fetch recent photos first, then received stickers and inline emoji, then LINE catalog and manifest updates and owned pack artwork. Keep due times and original queue order within each class. Do not reorder REC artwork into this queue. Use short bursts (up to eight requests, starting none after 750 ms) and recheck foreground demand between requests. Give mail and history their own opportunities even during large pack downloads. Native workers may reuse HTTPS connections for ordinary reads within a single profile, never for sends or event streams.

## Global sync health (RF-SW-HELM-008)

Show one tappable header icon across the connected pane strip, none in synthetic previews. Green circle: current and idle. Static green arrows: connecting, loading selected history or actively replicating history, chat media or Mail. Routine unchanged checks do not trigger the arrows. Yellow triangle overrides both green icons when a check is stale, one subsystem is unavailable, or outbox reconciliation needs attention. Red octagon takes precedence when both core lists are unreachable or denied, or the worker stops. Routine polling, background hydration and queued sends do not change the color.

The live dialog names the condition and shows each check, last successful check this run and global local-outbox counts. Distinguish REC feeds, media catalog replication, device index and transfers, and the last YouTube provider result. Report replication failures separately from provider results. Do not label available content by cache state, including in Sync Status. Include BUNK for eligible sessions, and distinguish unconfigured services from failed checks. Header and dialog use the same aggregate severity; a successful feed poll cannot clear a media failure. The sheet is observational. Group checks under their modules and local work under On This Device. Expand Offline content for cached/total counts and delayed retries for recent photos, received chat artwork and owned LINE pack artwork. Exclude evictions, cleared payloads, pack manifests and REC artwork from those totals. Use fixed slots for summaries, times and values. Only explicit disclosures change the scroll range at a fixed viewport and capability set. Server modules alone schedule collection; HELM automatically replicates published data and never requests provider refresh or forced probes. Done and Escape preserve drafts and navigation. Test with `make test`, `bash scripts/test_noc_fixture.sh` and the isolated system smoke suite, including partial Mail failure, loss of NOC and automatic recovery.

## Acceptance

On both targets, open the same synthetic NOC fixture, navigate MESS/FLOOR, browse older history, see new data without jumping the viewport, and send text. Kill/restart mid-send and reconcile without duplicates. Verify bounded work with a large SQLite fixture and collect frame intervals and window-fetch latency during scroll and updates; compare on an authorized physical device against a 16.7 ms frame budget before claiming 60 Hz. No test sends to real chat rooms or writes live goal state.

## Responsive navigation

Follow RF-SYS-HELM-NAV-001–006: module and collection names belong on their own panes. Title details by conversation, subject, session, contact, event, headline, episode, playlist or video. Keep thread position, event date and publication secondary. Hold a pane title to read it wrapped. Retain meaningful action labels and explain missing content or blocked operations without labeling available items as cached or stale.

1. A single screen uses the available width and height. Text and controls retain their normal size in ordinary windows; short windows get a compact home layout. Resize keeps the selected screen, draft, and scroll position (or keeps a conversation pinned to the bottom if it was already there).
2. When two usable portrait-width panes fit, show the navigation path in a horizontal strip; otherwise show only the deepest pane. Chats follow Home → MESS → selected chat scope → Conversation, with the menu remaining an independent column. Mail follows Home → MESS → account Inbox → Reader or Home → MESS → Mailboxes → account → folder → Reader, using the same unread tint, rail, dot and title emphasis as Chats. The message reader uses standard pane chrome, a subject and envelope header, and a vertically scrolling body rather than opening the full-pane chat inspector. A new selection replaces descendants, Back pops, and navigation reveals the new deepest pane. Each pane scrolls vertically and remains interactive while visible; the strip scrolls horizontally. The strip reserves one logical unit between adjacent content viewports for a noninteractive divider. It never paints over either pane’s content or edge indicators. Crossing the breakpoint does not change the navigation path.

Verify the layout and navigation with `make -j4 test analyze` and the isolated Chromium WASM preview (`podman compose run --rm wasm-preview`). No server protocol or storage changes are required.

## Apple SDL package contract

- Build the iOS client, benchmarks and guest probes from Altivec's prebuilt
  SDL 2.32.10 and SDL2_gfx 1.0.4 phone SDK. No SDL download, source patch,
  archive creation or dependency on a previous preview build. Package both
  notices and keep the armv7 5.0 / arm64 7.0 floors and installed identities.
- HELM owns native editing, remote transport events, the deferred background
  launch and transparent video composition. AVFoundation video is optional;
  reject unsupported playback without adding QuickTime. Browser and host
  builds continue to use their own targets' SDL implementations.
- Verify the normal IPA, media adapter, guest probes, benchmarks, host and
  WASM builds. On disposable iOS 6, check launch, the actual application class,
  input, background/resume and a standalone fixture without deployed credentials.

## Native Mac preview — AppKit text

- Deliver a resizable `refAInery.app` using the existing shared HELM renderer,
  controls, storage and synthetic data. Keep the browser and iOS clients.
  No separate Mac workflows. A native NOC connection must be opt-in; never
  open an existing account implicitly during a preview test.
- Use Altivec's static Core, SDL2 and SDL2_gfx with its default four Mac
  slices (PPC/i386 10.4, x86_64 10.9, arm64 11.0). Build with Podman Compose.
- Implement `text.h` in one MRC AppKit adapter: use the system font, handle
  UTF-8 fallback, emphasis, monospaced text, wrapping, end truncation, scale,
  transparent edges and ink bounds. Support both byte orders. Do not require
  Core Text, Pango or a bundled UI font. No QuickTime fallback.
- Acceptance: inspect the four Mach-O slices and resources, exercise the
  actual text backend and navigate the shared UI on disposable Tiger PPC,
  and regression-test host, WASM and iOS. Explicitly report untested runtimes.

## Shared SDL presentations

See [presentation styles and interaction contract](SPEC-presentations.md). A pane may present an anchored choice menu, a conversation action sheet, a secondary sheet, or a full-pane reader or dashboard. Confirmations and photos also belong to their originating pane. Only Sync Status is application-wide. Presentations rise from the bottom; Done belongs at the upper right. Cancel and Keep Running abandon operations. Ordinary navigation, search and transient notices remain independent. Chat inspection scrolls continuously, and LINE catalog and asset windows scroll independently of the conversation.

## Development increments

On iOS, first launch asks for an HTTPS NOC origin and a masked personal access token. Use the home screen’s FLOOR illustration, heading and After Hours palette before a cache opens; Account inherits the active theme. Check `/api/status` off the UI thread before saving a single device-only, unlocked Internet Password. Restore it without requiring network access. Sync Status → Account allows token replacement, return without changes, or confirmed sign-out before switching servers. Stop the old session before switching; preserve credential-scoped caches. Never treat Keychain failures as missing credentials or silently use a plaintext profile. Only explicit fixture builds retain file provisioning.

Standalone builds still use synthetic data. The iOS IPA can open a configured NOC over HTTPS with a runtime PAT and a separate SQLite projection scoped to the origin and credential. The `/` WASM client uses that listener's same-origin browser session or loopback trust. Both targets compile the same C NOC worker, protocol handling, SQLite projection, artwork pipeline and SDL UI. The browser adapter passes only HTTP bytes to the worker; it does not implement application workflows.

Under `RF-SYS-HELM-002` this candidate is not a release. Authenticate before opening the SQLite projection. The browser persists SQLite files as changed blocks in IndexedDB, keyed by origin and NOC credential scope. One active tab owns each scope. Flush the committed intent before dispatch; storage failure must block sending. Reopen a conversation at its saved event and inset, or follow the latest if previously pinned. Exercise cache pressure, reload during a lost acknowledgement and revocation during verification. Run the complete shared acceptance matrix on all supported targets before replacing a deployed bundle.

FLOOR list changes and cursors commit together from `/api/sync`; a reset retains the old cache until a replacement snapshot commits. Each listed FLOOR session (including children) and MESS conversation has a SQLite backfill job independent of selection. The worker commits one page and its progress together, prioritizes visible refreshes and does not publish off-screen history changes to the renderer. FLOOR uses transcript cursors and offsets. MESS polls room history revisions (timestamp fallback for older providers), walks backwards to the previous head, and reconciles removals only from complete, non-stale lists. This is not a gap-free unified feed: changes to older events outside the overlap, relations, statistics and some artwork still need independent invalidation and replication. See `TODO.md` for remaining acceptance gates. Native and browser profiles use normal NOC permissions, including target capabilities, for MESS text, supported artwork and FLOOR composer intents (goals, replies, steering and ad-hoc prompts). Tests use isolated fixtures only. The outbox stores exact serialized requests before dispatch, uses MESS status lookup before retrying uncertain sends, and repeats only the same durable FLOOR operation and payload. These checks do not replace the full release acceptance criteria.
