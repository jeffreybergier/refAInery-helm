# HELM media software checks

`make test-media` runs H15 through SDL navigation and its real SQLite projection,
shared session and native exact-file lease. The WAV and H.264/AAC MP4 are
generated from silence and a synthetic pattern. Both travel through a playlist
occurrence and Downloads, then through Downloads after deleting the playlist,
its occurrences and its catalog item rows. The same session confirms Play and
Pause for both routes. Stale projection rows over missing, partial and
truncated files cannot authorize playback, even with a different complete
revision present. The host transport simulates decode; these are not audible
playback or codec-compatibility checks.

H00 executes the same C scenario as `build/media-parity-test` (in
`make test-media`) and as WASM. The WASM run uses the actual C/JS bridge,
storage lease validator and media player, with a Node double for IndexedDB
reads and the HTML media element. This checks deferred load/transport results,
resume position, observation identity and ordering, queue selection and exact
revision admission; it does not simulate browser autoplay or run IDB transactions.

From HELM, using the pinned Compose service (no browser or serving step):

```sh
mkdir -p build/media-parity-wasm
podman compose run --rm --entrypoint emcc wasm-preview \
  -std=gnu11 -Wall -Wextra -Werror -Isource/shared -sENVIRONMENT=node \
  -sASYNCIFY -sWASM_BIGINT -sMODULARIZE -sSTACK_SIZE=1048576 \
  -sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString,HEAPU8 \
  source/tests/media_ui/media_parity_test.c source/shared/media_session.c \
  source/web/media_adapter.c -o build/media-parity-wasm/parity.mjs
node source/tests/media_ui/media_parity_wasm.mjs build/media-parity-wasm/parity.mjs
```

## Source and build ownership

Review the connected configurations in `scripts/build_ios_preview.py` and
`scripts/build_wasm_preview.sh` (not the disconnected synthetic preview).
Both link the shared SDL app; `main.c` includes the common route and media UI
headers, including the playback dispatch in `media_view.h`. Both also link
the same `media_session.c`, `media_store.c`, and portable
`source/native/media_{worker,wire,catalog,device}.c`. The latter directory's
name is historical: permission checks, REC wire/control and catalog replication,
download jobs, queue selection, viewing observations and bookmark policy are
not a second native implementation. Presentation decisions (what to show and which
commands are offered) remain in shared SDL; the adapter only implements how.

| Boundary | Responsibilities |
|---|---|
| Native C | `noc_platform.c` / `noc_transport.c`: native profile-cache and HTTP/TLS plumbing; `media_storage.c`: scoped filesystem records and exact local leases, with deferred release. `media_host.c` is a host-test transport, not the iOS decoder. |
| iOS | `account.m`: Keychain/profile and account UI; `text_coretext.c`, `composer.m`, `window.m`: text, input and native window/view integration. `media_adapter.m`: main-thread event relay, file-lease handoff, video surface geometry, fullscreen/fit, system metadata, remote commands, audio lifetime and lifecycle. The adapted `RDLPDownloadedPlayerViewController` owns one leased local AVPlayer item, prepares/seeks it, samples state, emits transport/interruption events and releases the lease. |
| WASM | `text_canvas.c`: Canvas text; `boot.js`, `noc_platform.c` (web), and `noc-*.mjs`: bootstrap/context, browser IO, worker/HTTP and SQLite persistence. `media_adapter.c` and `media-bridge.mjs`: ABI and main-thread marshalling. `media-http.mjs`: bounded fetch; `media-storage.mjs`: scoped IndexedDB, exact Blob lease and transactional store; `media-player.mjs`: HTML media element, decoder/events, surface/fullscreen/fit, metadata and Media Session callbacks, foreground and gesture policy. |

The host web tests check the preview link inputs and served media module list.
After the ordinary iOS Compose build, `source/iOS/tests/check.py source/shared`
checks the linked ARMv7 and ARM64 slices and their object dependencies:
shared UI calls session, session calls the player ABI, the iOS adapter uses
the single-item fork. The independent MRC fork does not open a bookmark store;
its starting position comes from the shared session and timing events return
to it. The copied legacy queue and UIKit controls are not linked. Shared
observations flow through the shared worker to REC, not back to a Retro-DLP
library or bookmark DB. The iOS adapter and independent imported-player
fixtures are compiled, linked and analyzed but not executed by cross-checks.

None of these checks substitutes for the NOC-hosted WASM, iOS 6, or modern
iOS system acceptance runs.
