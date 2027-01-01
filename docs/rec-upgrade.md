# Upgrading an existing HELM cache

An authenticated cache that has not built the REC list projection first
presents **Updating saved data**. Indexed caches take the normal startup
path without the extra screen. The published-list marker only determines
when to paint; all mandatory migrations must still succeed before Home,
the list loader, either worker, or outbox dispatch can start.

This is a first presentation, **not** background migration. SQLite still
does the upgrade on the UI thread after a short compositor/event-loop
handoff. Home is not usable until it finishes. A failed SQLite upgrade
keeps the application open on a status screen. Free device/browser
storage (or release a conflicting writer), then choose **Retry update**.
Do **not** delete the cache or clear site data: these can contain unsent
operations and drafts. If the failure repeats, contact support; freeing
space cannot change a configured page limit. Retry uses the same cache
and does not reset cursors, reseed, or replay sends. This recovery screen
covers mandatory connected schema initialization after the core store
opens. Core-store open and browser IndexedDB quota errors retain their
existing, separate handling.

Allowing a limited Home on failure is not just a presentation change:
the NOC worker multiplexes REC replication and outbox dispatch with the
other modules, and the readers and commands rely on the current schema,
projections and authority checks. A partial mode would need explicit
per-module readiness and admission rules and separate verification of
cached reads and send replay. Moving this transaction onto a worker would
also require validating connection and lifecycle ownership and the WASM
filesystem/mirror handoff. Neither is part of this change.

## Storage and publication

On first build, fill the `WITHOUT ROWID` projection and its totals, then
create the six existing secondary indexes. SQLite bulk-builds each tree
from sorted keys rather than incrementally splitting index pages. The
legacy backfill, totals, indexes and marker remain in the **same REC
transaction**. Current sync migrations and replication/publication rules
are unchanged. Existing indexes are not rebuilt; the startup change does
not compact an already-upgraded cache or make a second copy of it. Sorted
builds may use SQLite temporary storage, and still need headroom for the
growing database and its WAL. This is not an archive-size or memory cap.

The 64-character IDs are explicit ordering/seek tiebreakers in the
indexes, not just the implicit key SQLite appends. An integer rowid that
preserves that order still needs the text ID in those indexes, plus a
unique ID lookup and the rowid in the secondary trees. With the same
bulk-build strategy at 200k rows, a trial rowid table with a unique text
key added 134.0 MiB, versus 116.8 MiB for `WITHOUT ROWID`. Removing text
IDs from the index order instead would change the seek contract and
require a separate read and schema requalification.

`rec_list_schema` marker 5 adds `rec_list_heads`, one `(date_key,id)` per nonempty source. The upgrade seeks each source’s first key in `rec_list_source_date` in the same transaction. It does not rebuild the item indexes. Insert, delete and key-move triggers maintain that boundary; read/unread changes do not move it. On All Episodes open, the reader joins these heads to **current** active, known shows in the page snapshot, so changing show membership needs no item rewrite. A legacy NULL boundary uses the original ordered scan. Offset and continuation reads keep their original anchors.

## Local release-audit comparison

Fresh copies of the audit's pre-index 50k and 200k synthetic caches
(`helm-perf-rc/build/audit-startup/valid-{50000,200000}.sqlite`), with mixed
News/Podcast rows, tied dates, a staged continuation and a pending outbox
entry. The host probe links SQLite 3.43.2 from the release audit; the
baseline is `11674e0`. Time is the median of three runs of the mandatory
NOC schema initializer, not time to interactive Home. Storage is
checkpointed main DB growth above the seeded file:

| Legacy REC rows | Host time, before → sorted | Main DB growth, before → sorted |
| ---: | ---: | ---: |
| 50,000 | 264 → 205 ms | 46.4 → 29.3 MiB |
| 200,000 | 1,058 → 778 ms | 187.5 → 116.8 MiB |

With 4 KiB pages and the 50k audit fixture, a limit of 24,500 pages
failed in the baseline and succeeded with sorted indexes. At 18,000
pages both rolled back. These are fixture results, not universal limits.

The pinned release-audit WASM SQLite probe, run locally under Node with
the same SQL reordered and simulated IndexedDB cloning, measured:

| Legacy REC rows | WASM schema time, before → sorted | WAL after commit, before → sorted | Dirty bytes copied to mirror, before → sorted |
| ---: | ---: | ---: | ---: |
| 50,000 | 424 → 370 ms | 46.7 → 29.5 MiB | 93.4 → 59.0 MiB |
| 200,000 | 1,698 → 1,417 ms | 188.6 → 117.5 MiB | 376.3 → 234.5 MiB |

The mirror counts are main DB plus WAL blocks. They are not real
IndexedDB transaction times, storage quota, or peak browser memory. The
browser's existing durable flush before sending mutations is unchanged.
No new browser or iOS build/device timing was measured.

## Regression checks

```sh
make -j4 build/rec-test build/rec-view-test
build/rec-test
SDL_VIDEODRIVER=dummy build/rec-view-test --startup-upgrade
make -j4 test analyze
```

The 50k file-backed test forces `SQLITE_FULL`, verifies rollback and
integrity, then retries on the same connection. A reopen checks the
published keys, buckets, cursor, staged continuation, pending overlay,
exact outbox payload and cached content. The SDL test denies one of the
index builds, checks the visible failure and idle wait without worker
admission, then retries into Home with the real SQLite projection and a
stubbed NOC worker start.
