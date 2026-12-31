# Recent chat photo checks

- [x] 1. `source/native/noc_assets.{c,h}` and `source/tests/assets_test.c`: verify upgrade, protection under pressure, replay, expiry, retries and clear with `make build/assets-test && build/assets-test`.
- [x] 2. After 1, connect history and worker (`noc_sync.c`, `noc_worker.c`); exercise unopened-chat prefetch with `source/tests/noc_worker_test.c` and the synthetic NOC fixture (`bash scripts/test_noc_fixture.sh`).
- [x] Checkpoint: updated `docs/SPEC.md`; `make -j4 test analyze`, asset sanitizers, both synthetic fixture modes and the umbrella suite (`MEDIA_FIXTURE_REC="$PWD/refAInery-rec" scripts/test-all.mjs --with-spec` from the parent) passed.
- [x] WASM and iOS previews built. Chromium on an isolated synthetic NOC fetched both one-day-old photos from Home, skipped the 61-day-old photos and did not repeat the downloads after reload. iOS runtime was not exercised.
