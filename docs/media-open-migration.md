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

Startup lock errors are retried off the render thread, with no SQLite busy
wait during worker initialization. NOC retries after 100 ms and the media
worker after 200 ms; shutdown wakes either wait. Both restore the normal
500 ms timeout after initialization. Durable drafts, outbox records, and
media intents stay in place while workers wait.

Optional media maintenance probes for a 16,385th catalog row. A larger
legacy catalog keeps its existing indexes for that worker session; the probe
does not acquire a write lock. A new or small catalog gets the missing indexes
in one transaction. The read probe and build share a snapshot, so a concurrent
writer cannot grow the table between the size check and the build. Lock
contention is retried; shutdown or backgrounding can interrupt a build.
Legacy and partially upgraded profiles use compatible reads. A schema-cookie
change lets an already-open reader switch plans, without any `INDEXED BY`
dependency.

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

- `bunk-sync-test`: real WAL schema-write barrier at NOC startup, repeated
  attempts without going terminal, reads under the barrier, dispatch of a
  preexisting queued operation after release, draft retention, and shutdown
  before release.
- `media-store-test`: on-disk legacy reads under a held WAL writer lock,
  including a large profile that skips optional DDL; small-profile fallback,
  partial and completed upgrade on the same reader; checkpoint, duplicate
  playable occurrences, placeholder exclusion and deep window checks.
- `media-lane-test`: new media schema and native disk ownership contention
  recover after release, and shutdown can finish before schema lock release.
  A legacy profile is ready while locked; optional DDL and local revalidation
  for a small profile recover after release.
- `media-flow-test`: polls the real worker while a legacy cache with a persisted
  denial is locked; the remote playlist is still on disk but never displayed.
  An exclusive rollback-journal lock separately forces a reader attach to
  return BUSY and verifies that the next UI poll attaches after release.
- Review mutation: changing the covering order from `seek,item_id` to `seek`
  fails the pinned SQLite deep-window VM-work bound. Both SQLite builds and
  the host REC fixture passed with the covering order restored.

## Historical host measurements (before the size cap)

The same benchmark now skips optional DDL on its 50,000-occurrence fixture.
These numbers show the cost of keeping the legacy query plan.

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
file growth was 4,509,696 bytes (4.30 MiB).

A separate host rerun of the startup audit used SQLite 3.43.2 and 750,000
synthetic occurrences. On `perf/ship` (`11674e0`), the three builds took
878.6 ms total and the concurrent core-store open returned `SQLITE_BUSY`
after 502.1 ms. With the cap, optional maintenance took 0.33 ms and the
main file did not grow. These are host measurements, not device budgets.

## Limits

SQLite still serializes writers. Small optional builds hold the write lock
for the index transaction; the row cap is not a wall-clock deadline. Required
schema changes and ordinary writes can still contend. The owner/UI's core
store and outbox bootstrapping and its existing write timeout are unchanged;
startup retries apply to secondary workers, not to arbitrary foreground writes
or an external lock at initial app open. Large legacy catalogs keep the slower
count and deep-window plans until a later worker start finds the catalog small
enough to upgrade. Non-lock upgrade errors leave compatible reads in place
and are not retried until the next worker start. Permanent startup errors still
fail closed. No native iOS or WASM build, browser rendering, device work, live
profile, container or remote operation was used for this change.
