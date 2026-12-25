# refAInery SDL client — first release

The product is one mobile-first SDL2 client in portable C: home → module list → detail, with a plain-text composer. MESS opens chats, sends plain text, and renders rich message parts and artwork. FLOOR opens sessions and transcripts, submits goals, and replies where the session allows it. Mail, specialized FLOOR controls and replacing the legacy web UI are not part of this release. Production routing remains unchanged during development.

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
- Commit the outbox entry before dispatch. Persist operation identity, target, provider/account where needed, exact text, and status. A failed commit does not clear the draft. Unknown delivery must not become a second operation. An ad-hoc FLOOR prompt has no resume key; after an interrupted attempt it remains unknown without automatic replay. Preserve canonical server receipt states; local pending does not imply delivery. Scope on-disk data to the authenticated identity; never put a PAT in the projection database or build artifacts.
- Reads use immediate COUNT(*) plus bounded indexed OFFSET/LIMIT windows with stable tie breakers, fetched only for visible cells plus overscan, UITableView-style. Foreground navigation and scrolling must remain responsive while the visible window is refetched. The row cache is bounded and never grows with the database. Prepare changed windows during update; drawing reads prepared rows only. A transition retains a bounded copy of the outgoing visible rows, independent of the incoming window. Avoid re-layout/rendering of unchanged rows. Exercise mixed-script text and IME input on both targets before release.
- MESS artwork and rich parts stay off the render loop: the sync worker downloads and decodes images (bounded byte and pixel caps) and hands RGBA buffers through a bounded ready ring; the render loop only reaps ready buffers into a bounded LRU texture cache and touches textures on the main thread. Message parts are serialized once at history-commit time into a flat, NUL-free, length-prefixed stream stored in SQLite, so views decode it linearly instead of parsing JSON. Opening a detail window prefetches the visible window's artwork; duplicate and overflowing requests are dropped rather than queued. The compose LINE pack picker previews pack-asset media through the same bounded worker pipeline (a "pack:"-prefixed media key builds the /api/mess/line-packs/media fetch), prefetching only the visible rows and reaping decoded buffers into a separate bounded LRU texture cache, so picker browsing never evicts conversation artwork.
- The default art direction is oxidized brass, old enamel, and soot, with readable text, conventional controls and minimal motion in dense screens. Theme tokens and ornamental rendering are separate from app state. Keep all workflows usable independently of color.
- Use Altivec conventions, warning-as-error Clang builds and zero Clang Static Analyzer findings. Both target builds and the packaged SDL code must meet the agreed warning policy. The iOS 6 VM proves runtime behavior, not iOS 5 compatibility or real-device performance.

## Acceptance

On both targets, open the same synthetic NOC fixture, navigate MESS/FLOOR, browse older history, see new data without jumping the viewport, and send text. Kill/restart mid-send and reconcile without duplicates. Verify bounded work with a large SQLite fixture and collect frame intervals and window-fetch latency during scroll and updates; compare on an authorized physical device against a 16.7 ms frame budget before claiming 60 Hz. No test sends to real chat rooms or writes live goal state.

## Responsive navigation

1. A single screen uses the available width and height. Text and controls retain their normal size in ordinary windows; short windows get a compact home layout. Resize keeps the selected screen, draft, and scroll position (or keeps a conversation pinned to the bottom if it was already there).
2. When two usable portrait-width panes fit, show the existing Home → List → Detail path in a horizontal strip; otherwise show only the deepest pane. A new selection replaces descendants, Back pops, and navigation reveals the new deepest pane. Each pane scrolls vertically and remains interactive while visible; the strip scrolls horizontally. Crossing the breakpoint does not change the navigation path.

Verify the layout and navigation with `make -j4 test analyze` and the isolated Chromium WASM preview (`podman compose run --rm wasm-preview`). No server protocol or storage changes are required.

## Development increments

Standalone builds still use synthetic data. The iOS IPA can open a configured NOC over HTTPS with a runtime PAT and a separate SQLite projection scoped to the origin and credential. The `/helm/` WASM candidate uses that listener's same-origin browser session or loopback trust. Both targets compile the same C NOC worker, protocol handling, SQLite projection, artwork pipeline and SDL UI. The browser adapter passes only HTTP bytes to the worker; it does not implement application workflows.

Under `RF-SYS-HELM-002` this candidate is not a release. The browser's SQLite projection is currently ephemeral and browser fixture sends are not yet covered; the deployed browser's reading position on reload must not regress at cutover. Run the complete shared acceptance matrix on all supported targets before replacing a deployed bundle.

FLOOR list changes and cursors commit together from `/api/sync`; a reset retains the old cache until a replacement snapshot commits. Each listed FLOOR session (including children) and MESS conversation has a SQLite backfill job independent of selection. The worker commits one page and its progress together, prioritizes visible refreshes and does not publish off-screen history changes to the renderer. FLOOR uses transcript cursors and offsets. MESS polls room history revisions (timestamp fallback for older providers), walks backwards to the previous head, and reconciles removals only from complete, non-stale lists. This is not a gap-free unified feed: changes to older events outside the overlap, relations, statistics and artwork still need independent invalidation and replication. See `TODO.md` for remaining acceptance gates. Fixture-only writes support MESS plain text and durable FLOOR composer intents (goals, replies, steering and ad-hoc prompts). Remote profiles are read-only. The outbox stores exact serialized requests before dispatch, uses MESS status lookup before retrying uncertain sends, and repeats only the same durable FLOOR operation and payload. These checks do not replace the full release acceptance criteria.
