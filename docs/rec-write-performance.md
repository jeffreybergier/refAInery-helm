# REC write contention probe

`make build/rec-writes-test && build/rec-writes-test` checks parity, rollback,
reopen, receipt retirement and VM-step budgets at 6,144 rows. For larger
profiles run `build/rec-writes-test --profile 50000`. `--detail` prints
statement timings; `--key-churn` changes every non-null replacement date.
Wall time and `SQLITE_BUSY` are measured, not asserted in CI.

The probe uses a fresh local database per run (4 KiB pages, WAL, synchronous
FULL, auto-checkpoint off for both connections) and 32 mixed News/Podcast
sources, with tied dates, inactive feeds, overlapping membership, and read,
resume and history states. A bulk folder mark durably covers 4,800 or 39,063
items. The reject goes through the real outbox dispatcher. The replacement
has new/deleted keys, mostly matching dates/sources, refreshed titles, and a
covered receipt from the old epoch. The fixture seeds the large staging
backlog in SQL but uses the real sync for its continuation and final publish.
A second connection reads the committed projection after `BEGIN IMMEDIATE`,
then attempts a real single-item mark with the default 500 ms busy timeout.
The transaction timings include that read/probe handoff. The reject timing
covers its final transaction, not the separate pre-send commit.

To compare revisions, link the same `source/tests/rec_writes_test.c` against
that revision's `noc_sync.c`, `noc_outbox.c`, `noc_assets.c`, and `store.c`, as
in the Makefile recipe. Use `--unindexed` for `cffe061`.

## Linux host results

SQLite 3.55.0, Ryzen AI Max+ 395. Median writer-lock time (ms), three runs
per cell:

| Rows | Operation | `cffe061` (no list indexes) | `a3bc389` | Patched |
| ---: | --- | ---: | ---: | ---: |
| 6,144 | Bulk mark | 10.7 | 104.0 | 25.2 |
| 6,144 | Reject / undo | 10.7 | 103.6 | 29.2 |
| 6,144 | Final snapshot | 84.1 | 345.3 | 106.1 |
| 50,000 | Bulk mark | 108.0 | 1,262.0 | 275.0 |
| 50,000 | Reject / undo | 141.7 | 1,227.0 | 309.6 |
| 50,000 | Final snapshot | 1,165.4 | 4,467.8 | 1,134.1 |

At 50,000 rows, VM steps went from **15.780M / 15.074M / 53.937M** to
**6.934M / 8.095M / 29.794M** (mark / reject / publish). The competing mark
succeeded on all three patched bulk-mark and reject runs (about 334–336 ms
end to end), versus no successes on `a3bc389` (about 501–503 ms before
failure). The foreground indexed count took 0.11–0.21 ms with the patch.
The competing mark still timed out in every 50,000-row snapshot trial on all
three revisions. In one full-date-churn run the final lock was 1,197 / 4,548 /
1,719 ms across the three revisions respectively.

WAL bytes after both connections finished, including the successful single
mark where applicable, at 50,000 rows:

| Operation | `cffe061` | `a3bc389` | Patched |
| --- | ---: | ---: | ---: |
| Bulk mark | 13,394,152 | 59,377,472 | 36,692,752 |
| Reject / undo | 13,390,032 | 59,365,112 | 31,526,272 |
| Final snapshot | 143,182,392 | 191,501,752 | 123,966,712 |

The seeded main DB was 63,631,360 / 115,044,352 / 115,048,448 bytes: the patch
retains the read indexes and adds one 4 KiB schema page to this fixture. After
the snapshot the logical size was 142,815,232 / 190,865,408 / 195,010,560
bytes, including reusable pages. Retaining and growing existing item payload
rows can pack less tightly than promoting the fresh copies; the patched DB
had 115,695,616 bytes outside the freelist versus 111,501,312 on `a3bc389`.
No checkpoint policy or compaction change is needed to apply the patch.

## Bounds and tradeoffs

* Mark/undo changes only `seen` and its two dependent indexes, and nets bucket
  changes per source/state. The outbox still stores membership for **all**
  targets, including rows already seen, because later canonical deltas may
  change their read state. Bulk retire/reject temporarily stores one ID and
  a seen bit per affected item; small deletes stay on the row trigger path.
* At 4,096 or more targets, only the seen-index update may raise that
  connection's pager cache to 8 MiB; the old setting is restored even on
  statement error. This is not a bound on transaction work or on all SQLite
  memory. In a 50k exploratory run, the same update without the larger pager
  held the mark lock for about 421 ms; the cap provides timeout headroom.
* Publication retains unchanged canonical rows and reconciles final keys once
  after covered receipts retire. It still scans the replacement and deletes
  staging rows under the single writer lock. Unchanged derived keys are not
  rewritten, but the final comparison is linear, and high key churn costs
  more. Neither the timeout nor commit boundaries were changed. There is no
  guarantee of a concurrent writer succeeding during a large replacement.
