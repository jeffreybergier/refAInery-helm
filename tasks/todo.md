# SDL presentation verification checklist

For each numbered slice first reproduce the missing behavior in `source/tests/render_loop_test.c`, then run `make -j4 build/render-loop-test && SDL_VIDEODRIVER=dummy build/render-loop-test` after implementation. Paths below are relative to `source/shared/` unless noted. At each checkpoint review the diff and run `make -j4 test analyze`.

- [x] 1. Scope menu (`presentation.h`, `main.c`, `controls.h`, `views.h`): test below-pane start, final anchor, exit, no click-through, idle and resize.
- [x] 2. After 1: sort and tier menus (`controls.h`, `main.c`, `views.h`): test checkmarks, disabled items, keyboard, multi-select and overflow.
- [x] Checkpoint: verify compact and multi-pane focus restoration.
- [x] 3. After 1: Mail alert (`mail_toolbar.h`, `mail_compose.h`, `presentation.h`, `main.c`): verify safe Escape, stale placement rejection and one confirmed submission.
- [x] 4. After 3: goal alert and action sheet (`main.c`, `controls.h`, `views.h`): remove timed re-tap; test permission changes, outside cancel and one confirmed cancellation.
- [x] Checkpoint: review destructive paths with synthetic targets only.
- [x] 5. After 1: quoted message sheet (`presentation.h`, `controls.h`, `views.h`, `main.c`): verify Done, thread action, grabber, scroll and safe dismissal.
- [x] 6. After 5: sync and Agents (`sync_ui.h`, `controls.h`, `main.c`, `views.h`): verify app vs pane scope, refresh and participant switching.
- [x] 7. After 5: LINE (`main.c`, `views.h`, `controls.h`, `store.c` if necessary): verify later windows, thumbnails, Back restores catalog, explicit import and attach without send.
- [x] Checkpoint: exercised sheets with synthetic data in both themes. Reviewed Cleanroom captures of Agents, LINE assets, quoted messages and Sync Status. Theme-switch and reload checks passed.
- [x] 8. After 1: reader (`reader.h`, `main.c`, `views.h`, `controls.h`): reach final line by scroll, Done right, Quote left; preserve source position.
- [x] 9. After 8: statistics and media (`dashboard.h`, `main.c`, `controls.h`, `views.h`): verify chart hits, aspect fit, dismissal and underlying context.
- [x] Checkpoint: audit all old input exceptions and obsolete close controls.
- [x] 10. After 1–9: update `source/tests/system/{scenarios.mjs,smoke.test.mjs}` for new journeys, retaining nonmodal navigation checks. Run `bash scripts/test_noc_fixture.sh`, `podman compose run --rm wasm-preview system-test`, `node --test source/tests/system/smoke.test.mjs`, `node source/tests/system/run.mjs`.
- [x] 11. Build `podman compose run --rm ios-preview` and `podman compose run --rm wasm-preview`; verify the browser with synthetic data.
- [ ] Native visual verification: the iOS 15 VM failed SDL renderer initialization; the iOS 6 VM had an existing session. Recheck on a graphics-capable test VM.
- [x] 12. Published `8d1629e` to main. Restarted idle NOC; the service was active, the coordinator was available, and all eight served `/helm/` assets matched the release build byte for byte. WASM SHA-256: `0f4bb091a3bd74cadc95298087402d31a57982e175c8c3c914f1f70f1e7becde`.
