# refAInery SDL client — first release

The product is one mobile-first SDL2 client in portable C: home → module list → detail, with a plain-text composer. MESS opens chats and sends plain text. FLOOR opens sessions and transcripts, submits goals, and replies where the session allows it. Mail, rich media, specialized FLOOR controls and replacing the legacy web UI are not part of this release. Production routing remains unchanged during development.

## Capability map

| Capability | Contract | Depends on |
|---|---|---|
| `client-store` | SQLite projections, immediate row counts with bounded virtualized windows, durable outbox, atomic cursors | — |
| `client-viewport` | Themeable SDL navigation and bounded visible-row rendering | `client-store` |
| `client-listview` | Generic virtualized list core: scroll physics, indicator and window dispatch behind a data-model vtable | `client-viewport` |
| `client-sync` | NOC reads and mutations, with status reconciliation after reconnect | `client-store` |
| `client-native` | Altivec SDL2 + AltivecCore libcurl/SQLite; iOS 5.0 ARMv7 deployment target | `client-viewport`, `client-sync` |
| `client-web` | NOC-hosted WASM, browser Fetch and persistent SQLite off the render loop | `client-viewport`, `client-sync` |

## Invariants

- A view is populated only from committed SQLite state. Network results are staged transactionally. FLOOR applies a change and its resume cursor together; MESS invalidation refreshes window reads. The render loop performs no network I/O, JSON parsing, or media decoding; reads are small index-local window fetches on the UI thread.
- Commit the outbox entry before dispatch. Persist operation identity, target, provider/account, exact text, and status. Unknown delivery must not become a second operation. Preserve canonical server receipt states; local pending does not imply delivery. Scope on-disk data to the authenticated identity; never put a PAT in the projection database or build artifacts.
- Reads use immediate COUNT(*) plus bounded indexed OFFSET/LIMIT windows with stable tie breakers, fetched only for visible cells plus overscan, UITableView-style. Foreground navigation and scrolling must remain responsive while the visible window is refetched. The row cache is bounded and never grows with the database. Avoid re-layout/rendering of unchanged rows. Exercise mixed-script text and IME input on both targets before release.
- The default art direction is oxidized brass, old enamel, and soot, with readable text, conventional controls and minimal motion in dense screens. Theme tokens and ornamental rendering are separate from app state. Keep all workflows usable independently of color.
- Use Altivec conventions, warning-as-error Clang builds and zero Clang Static Analyzer findings. Both target builds and the packaged SDL code must meet the agreed warning policy. The iOS 6 VM proves runtime behavior, not iOS 5 compatibility or real-device performance.

## Acceptance

On both targets, open the same synthetic NOC fixture, navigate MESS/FLOOR, browse older history, see new data without jumping the viewport, and send text. Kill/restart mid-send and reconcile without duplicates. Verify bounded work with a large SQLite fixture and collect frame intervals and window-fetch latency during scroll and updates; compare on an authorized physical device against a 16.7 ms frame budget before claiming 60 Hz. No test sends to real chat rooms or writes live goal state.

## Development increments

The default build still opens a clearly labeled synthetic, local-only viewport harness. The ARMv7 IPA additionally supports opt-in native NOC sync: HTTPS with a runtime PAT, a separate SQLite projection scoped to the origin and credential, and a worker for all HTTP and JSON. Opening a cached projection does not assert current connectivity. Desktop and standalone WASM preview builds remain synthetic. The normal NOC's `/helm/` route reads FLOOR without writes. It uses the browser's authenticated NOC session on the protected listener and existing loopback trust on the separate trusted-local listener. It renders the shared SDL UI without a second HTML workspace. It does not replace the standard NOC homepage or run a separate service.

Native FLOOR list changes and cursors commit together from `/api/sync`; a reset retains the old cache until a replacement snapshot commits. The selected FLOOR transcript keeps its own cursor and older-page position. MESS refreshes conversation lists and selected history by polling; rich content and live event invalidation are not part of this increment. Fixture-only writes support MESS plain text, managed FLOOR replies, and new FLOOR goals. Remote profiles are read-only. The outbox stores exact serialized requests before dispatch, uses MESS status lookup before retrying uncertain sends, and repeats only the same durable FLOOR operation and payload. These checks do not replace the full release acceptance criteria.

The connected browser increment opens the FLOOR session list and the latest branch at conversation tier, pages older entries, catches up after append, and restores an open transcript and reading position on tab reload. A dedicated browser worker handles same-origin fetch, SSE, JSON, and atomic persistent IndexedDB projections and cursors; SDL renders an in-memory SQLite projection. This is not the final persistent SQLite browser backend. The cache is scoped to an authenticated NOC context, and cached state is labeled during an outage. A revoked browser session stops sync and hides the projection. Browser mutations, MESS, Config, advanced FLOOR controls, and assistive-technology parity are not implemented by this increment. No legacy routes are removed.
