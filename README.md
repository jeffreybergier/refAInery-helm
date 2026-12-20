# refAInery Foundry

Foundry is the mobile-first SDL2 client preview. The default finish is soot, oxidized brass and enamel. **Switch finish** demonstrates that palette and chrome live apart from navigation, text layout and data. The shell uses a standard home → list → detail stack; MESS and FLOOR share the scroll and composer machinery.

**The standalone preview is synthetic.** Its “Queue” writes only a local preview entry. The ARMv7 IPA has an opt-in NOC mode, and the bundle served by NOC at `/foundry/` connects read-only to FLOOR. The full release contract and remaining work are in [SPEC.md](docs/SPEC.md).

## Build and check

On Linux with Clang and the SDL2, SQLite, PangoCairo, libcurl and cJSON development headers:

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

WASM links the same SQLite source version as the pinned Altivec image. To serve the connected preview, set `REFAINERY_NOC_FOUNDRY_DIR` to the absolute path to `build/wasm-preview` in an **isolated** NOC instance and visit `/foundry/` on the PAT-protected listener over HTTPS or loopback. Use the companion NOC and FLOOR changes for `/foundry/context`, `/api/sync?ready=1`, and `format=text` transcript reads. The dedicated PAT-free listener does not serve this bundle. The browser needs the cross-origin isolation headers NOC supplies for threaded WASM. Use **2 / Enter** to open a FLOOR transcript, **Page Up / Page Down** to move, and **L** when Load older is offered.

**Open browser workspace** opens the HTML controls for FLOOR, Messages, Mail and Config. Writes are disabled unless the isolated NOC listener sets `REFAINERY_NOC_FOUNDRY_WRITES=1`. See [rollout and cutover](docs/browser-cutover.md) for proposed URL compatibility and outstanding acceptance gates.

The smoke tests open and close their own tabs in the `pw` test browser, using no deployed service or live data:

```sh
node --test source/tests/*_test.mjs
node scripts/test_browser_noc.mjs /path/to/noc-checkout build/wasm-preview
node scripts/test_browser_noc.mjs /path/to/noc-checkout build/wasm-preview --workspace
```

## Native NOC on the disposable VM

Launch once without a profile to create `Library/Application Support/refAInery/FoundryPreview/` in the app's data container. For an opt-in run, provision a new `noc.profile` there, owned by `mobile` and mode `0600`, with two newline-terminated lines: the HTTPS origin (no path) and the PAT. Supply the PAT via standard input or another private provisioning channel, never a shell command argument, URL, build input, source, or log. This test provisioning file is plaintext; use a dedicated disposable PAT and discard the VM when done. Restart the app to change profiles. The origin plus credential select a distinct cache; token rotation deliberately opens a new cache. The IPA uses the Altivec CA bundle by default.

For fixture testing, start `scripts/noc_fixture.mjs` as shown in `scripts/test_noc_fixture.sh`: Node runs the real NOC HTTPS handler with synthetic backends on host loopback. Forward only that port to the guest via SSH reverse forwarding and add the fixture CA as `fixture-ca.pem` alongside the profile. Only profiles using `https://127.0.0.1:<port>` and that explicit test CA can write. The host-only trusted-local NOC port 8000 is not used. To test deployed HTTPS, use a separate read-only profile and dedicated VM PAT, with the public NOC origin and built-in CA bundle; the fixture must never forward to deployment.

```sh
make -j4 test analyze
bash scripts/test_noc_fixture.sh   # requires sibling NOC and MESS checkouts
```

The Compose iOS build also produces standalone ARMv7 `noc-probe` and `noc-sync-test` binaries outside the IPA. Copy them and the public fixture certificate to the guest. Both read the PAT on standard input: `noc-probe ORIGIN CA`, or `noc-sync-test ORIGIN CA DB MODE` with `online`, `resume`, `reset`, `offline`, `send`, `reconcile`, or `floor-write`. Use only fixture modes for write tests. The fixture slow-ACK switch delays the response after the MESS ledger records its effect.

## Still to do before real use

- Keychain-backed native provisioning, account lifecycle UI, persistent browser SQLite, and production write policies. The browser preview and remote native profiles are read-only.
- Complete FLOOR intake and detail controls, MESS chat and mail, Config, and browser accessibility before replacing any legacy application view.
- Full-length, variable-height transcript rows and mobile IME coverage beyond the preview. Current rows show bounded excerpts.
- Actual iOS 5.0 execution, and frame-time/memory measurements on authorized physical hardware while receiving realistic live updates. No frame-rate claim follows from running under QEMU.

The compiler and Clang analyzer gate the client translation units. The iOS SDL compatibility build also treats compiler warnings as errors; this does not mean the entire third-party SDL or SQLite codebase has passed static analysis.
