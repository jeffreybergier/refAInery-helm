# refAInery Foundry

Foundry is the mobile-first SDL2 client preview. The default finish is soot, oxidized brass and enamel. **Switch finish** demonstrates that palette and chrome live apart from navigation, text layout and data. The shell uses a standard home → list → detail stack; MESS and FLOOR share the scroll and composer machinery.

**This build is deliberately synthetic.** It makes no network calls, does not sign into NOC from iOS, and does not send commands to a real provider. “Queue” writes a local outbox entry before it appears. It does not claim delivery. The full release contract and remaining work are in [SPEC.md](docs/SPEC.md).

## Build and check

On a Linux development system with Clang, SDL2, SQLite and PangoCairo development headers:

```sh
make -j4 test analyze
make demo
build/refainery-preview --preview-db build/local-fixture.sqlite
```

The desktop and browser previews use an in-memory SQLite database by default; `--preview-db` makes an isolated desktop fixture persistent. iOS uses a database in the preview app’s own sandbox. The preview seeds 120 lists per module and over 12,000 timeline rows per module at startup. There is no pagination UI: row counts come from COUNT(*) immediately and the renderer refetches only a bounded window of visible cells (indexed OFFSET/LIMIT), UITableView-style. Visible-row drawing and the bounded texture cache do not grow with the database. The scroll physics, virtualization and indicator live in a domain-free `listview` core driven by a small data-model vtable (count, row height, window fetch, row draw), so any list of data can reuse the same feel; `build/listview-test` exercises the core with a fake model. Tests include a deep window query with no table scan or sort, cursor rollback, restart, and duplicate operations. `make test` also renders home and chat to BMP under `build/`.

On desktop/browser, keys **1 / 2** open MESS / FLOOR, **Enter** opens the first visible list item, and **Esc** goes back. On iOS the preview uses Core Text and the system keyboard via SDL. For the ARMv7 IPA, seed the project's SDK volume once from the archives in
`~/.altivec/.altivec-sdk` (same flow as the other Altivec apps), then build:

```sh
podman compose --profile tools run --rm -e ALTIVEC_SDK_ARCHIVE_DIR=/root/.altivec-sdk altivec-sdk install
podman compose run --rm ios-preview
```

The output is `build/ios-preview/RefAIneryPreview.ipa`, targeting iOS 5.0 with the iOS 8.4 SDK and AltivecCore SQLite. Install only on the approved disposable iOS test VM and launch from the icon or `uiopen refainery-foundry-preview://`. The pinned SDL2 source gets narrow compatibility patches for the iOS build; joystick/accelerometer and Core Audio aren't built in this preview. This is not a reusable Altivec SDL2 package yet.

```sh
podman compose run --rm wasm-preview
sh scripts/analyze_wasm_preview.sh
```

WASM links the same SQLite source version as the pinned Altivec image. To serve the preview, set `REFAINERY_NOC_FOUNDRY_DIR` to the absolute path to `build/wasm-preview` in an **isolated** NOC instance and visit `/foundry/` on the PAT-protected listener over HTTPS or loopback. Do not expose the trusted-local listener. The browser needs the cross-origin isolation headers NOC supplies to launch the SQLite worker.

## Still to do before real use

- Authenticated transports (AltivecCore libcurl on iOS; Fetch in WASM), per-account persistent cache on the web, authoritative FLOOR sync and MESS history, and real send/status reconciliation. The outbox tests prove local durability only.
- Full-length, variable-height transcript rows and mobile IME coverage beyond the preview. Current rows show bounded excerpts.
- Actual iOS 5.0 execution, and frame-time/memory measurements on authorized physical hardware while receiving realistic live updates. No frame-rate claim follows from running under QEMU.

The compiler and Clang analyzer gate the client translation units. The iOS SDL compatibility build also treats compiler warnings as errors; this does not mean the entire third-party SDL or SQLite codebase has passed static analysis.
