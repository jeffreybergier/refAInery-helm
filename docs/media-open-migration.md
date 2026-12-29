# YouTube media catalog: opening a legacy profile

The baseline is `perf/batch` at `a3bc389`. At `cffe061`, a media profile had
`media_rows_v1`, `media_checkpoint_v1`, and the two full seek/job indexes.
`a3bc389` also created three partial indexes during `rf_media_store_open`,
including on the SDL thread. In the RED test, a second connection's WAL
`BEGIN IMMEDIATE` held through the open produced `RF_MEDIA_BUSY` and a NULL
reader with SQLite 3.43.2 (0.537 s wall time for the test, including setup).
HELM discarded that status and did not try to attach again.

The owner initializes the core profile; the media worker connects to it
without rerunning unrelated core migrations. It creates the required media
schema only on a new or incomplete profile. It retries startup lock errors
without granting access in the meantime. SDL attaches without DDL or a lock
wait after the worker publishes readiness with the cached access state. A
transient reader-attach `BUSY` is retried by the existing poll. An explicit
cached denial hides remote rows. No profile IDs or stored credentials change.

The worker builds the optional indexes in separate commits, retries lock
contention, and can interrupt a build when stopped or backgrounded. Legacy and
partially upgraded profiles use compatible reads. A schema-cookie change lets
an already-open reader switch plans, without any `INDEXED BY` dependency.

## Reproduce on the host

Use the checked-out dependency revisions and a locally available copy of the
SQLite archive pinned in `scripts/build_wasm_preview.sh`. No network is needed
for the following commands; the suite's HTTP fixture uses loopback.

```sh
mkdir -p build/sqlite build/tmp
export TMPDIR="$PWD/build/tmp"
pin=/path/to/local/sqlite.zip
printf '%s  %s\n' a17ac8792f57266847d57651c5259001d1e4e4b46be96ec0d985c953925b2a1c "$pin" | sha256sum -c -
unzip -jo "$pin" '*/sqlite3.c' '*/sqlite3.h' -d build/sqlite
clang -O2 -c build/sqlite/sqlite3.c -o build/sqlite/sqlite3.o
make -B -j4 test analyze DB_FLAGS=-Ibuild/sqlite 'DB_LIBS=build/sqlite/sqlite3.o -ldl -pthread'
(cd build && for run in 1 2 3; do ./media-store-test --bench-open; done)
make -B -j4 bench-rec DB_FLAGS=-Ibuild/sqlite 'DB_LIBS=build/sqlite/sqlite3.o -ldl -pthread'
make -B -j4 test analyze  # rebuild with system SQLite
```

- `media-store-test`: on-disk committed legacy catalog under a held WAL writer
  lock; fallback, partial and completed upgrade on the same reader; checkpoint,
  duplicate playable occurrences, placeholder exclusion and deep window checks.
- `media-lane-test`: new media schema startup returns BUSY under a writer lock
  and recovers after release. A legacy profile is ready while locked, and
  optional DDL and local revalidation recover after release.
- `media-flow-test`: polls the real worker while a legacy cache with a persisted
  denial is locked; the remote playlist is still on disk but never displayed.
  An exclusive rollback-journal lock separately forces a reader attach to
  return BUSY and verifies that the next UI poll attaches after release.
- Review mutation: changing the covering order from `seek,item_id` to `seek`
  fails the pinned SQLite deep-window VM-work bound. Both SQLite builds and
  the host REC fixture passed with the covering order restored.

## Host measurements

Three runs, Linux x86-64 / Btrfs / Clang 23.1.7 / SQLite 3.43.2. The benchmark
seeds one synthetic playlist with 50,000 occurrences, 5,000 canonical items,
500 placeholders, and one local copy with 500 occurrences. The reader is the
same connection before and after migration. Times are milliseconds.

| Operation | Legacy under writer lock | After upgrade |
| --- | ---: | ---: |
| Reader attach | 0.020–0.022 | — |
| Playlist lookup with playable count | 7.92–8.83 | 0.50–0.57 |
| Video count | 6.21–6.54 | 1.88–1.93 |
| Deep window (last 12 videos) | 6.45–6.87 | 1.51–1.60 |

The optional DDL took 59.3–64.4 ms on the worker-side connection. Checkpointed
file growth was 4,509,696 bytes (4.30 MiB). This fixture is not a reproduction
of device storage or of the larger timings reported in the original review.

## Limits

SQLite still serializes writers: an index build occupies the writer slot for
that statement, and an unrelated write may hit its normal busy timeout. Legacy
reads still do more work until the upgrade lands, especially on larger
playlists. Non-lock upgrade errors leave compatible reads in place and are not
retried until the next worker start. Failure to initialize the worker or load
its persisted access state leaves the UI catalog closed rather than exposing
an unchecked cache. No native iOS or WASM build, browser rendering, device
work, live profile, container or remote operation was used for this change.
