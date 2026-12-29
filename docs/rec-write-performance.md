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

## News paging and write cost

News merges ordered ranges from eligible sources using the existing source/date
index. Unread skips feeds with zero unread buckets and uses the existing
global seen index only when total unread is at most two pages. With many
unread keys in the shared catalog, it can still walk runs of read keys inside
a feed with unread items. This is an intentional read-side trade-off: a trial
source/unread index also indexed unplayed podcasts and added 10.8 MiB at
50,000 items. In a host probe the 50,000-row bulk mark held the writer lock
longer than the 500 ms competing-writer timeout with that index. The extra
index was dropped; News paging adds no schema or write amplification.

## Integration with asynchronous reads

`perf/rec-final` records publication and effective overlay revisions in the
same transactions as the data they describe. For a bulk seen change, SQLite
materializes the grouped bucket moves once on the writer connection. The
revision update examines the changed sources **before** opposite moves can net
to zero in the totals. No per-item revision trigger runs on this path. The
existing 6,144-row VM-step limits (170 / 235 / 850 steps per row for mark,
reject and publish) and the 500 ms writer busy timeout still apply.

A page worker reads the token before using a seek anchor, in the same WAL
snapshot as its rows. Pane generation, collection and scope must also match
at handoff. A local mark can invalidate News without invalidating Up Next,
and an unchanged wire cursor can still publish a new local generation.
Pending notices can update without reranking a page. On the 50,000-episode
fixture, READY validation at rest read one 105-step statement on the host
under a concurrent WAL writer; page and rank queries stay off that path.

The pager opens SQLite with `SQLITE_OPEN_READONLY`. Each REC request ends
its read transaction before exposing READY, so neither a paused UI nor a
long wheel burst can retain a WAL snapshot or reserve the writer. During
motion, a matching page can extend the displayed committed projection even
if a newer commit occurs after the read. The count, order, rows and seek
anchors still describe the same model. Superseded generations and scopes
are discarded.

Only when a scoped version conflict leaves the requested viewport uncovered
does the reader count and fetch a fresh window (up to 64 rows) in one read
transaction. It uses an offset rather than the old seek anchor. If the
destination moved while reading, the result is only adopted if it still
covers the requested viewport; a reversal back into the old window needs
no replacement. Adoption swaps the version, count and rows together, keeping
the requested offset unless the collection shrank. The normal worker path
does no SQL on the moving UI thread.

While waiting, paint and hit testing stay within the last prepared window.
A clamp counts as missing intended content in the deep benchmark, whose
travel is measured at the presented position. At rest, READY needs fresh
validation; the settling frame also checks for changes with no READY or
sync notification. If the loader is unavailable, the UI fills synchronously
in a read transaction only when motion leaves the prepared window.

Paint does not authorize a row or a label-based REC action. Connected list
motion does not run those actions; at rest, row activation revalidates its
target at the painted position and a changed view refreshes its controls.
Play READY waits for rest, then matches the current playlist projection
before playback; a stale result is discarded and requested again. A Play
without a loader reads its scope and playlist in one fresh transaction.
The fresh read is the validation point, not a reservation against future
writes. An already-started queue stays frozen as before. A canceled Play
exits between statements or at a SQLite VM progress checkpoint and does not
interrupt the next page request.

Device cache clocks distinguish settings, file labels/verification, and
Downloaded membership. The media lane waits for core REC tables before
installing those clocks. Old downloaded rows are adopted in place, and an
upgraded reopen does not need a writer lock for podcast schema work. A legacy
settings row remains usable before the file table exists. Payload metadata and
byte-progress-only updates do not change Downloaded membership. See
`docs/media-open-migration.md` for the separate YouTube catalog upgrade.

### Integrated write profile (Linux, 2026-12-29 UTC)

Median writer-lock ms over three interleaved before/after runs of
`rec-writes-test --profile <rows>`. Before is the three merges at `c828176`
without the integration fixes, not the older unoptimized `a3bc389`.

| SQLite | Rows | Mark | Reject | Publish |
| --- | ---: | ---: | ---: | ---: |
| 3.55.0 | 6,144 | 27.8 → 27.0 | 31.8 → 31.1 | 117.2 → 115.5 |
| 3.55.0 | 50,000 | 304.3 → 307.8 | 326.2 → 319.7 | 1,243.6 → 1,159.7 |
| 3.43.2 | 6,144 | 27.9 → 25.9 | 27.7 → 29.6 | 106.0 → 105.5 |
| 3.43.2 | 50,000 | 301.8 → 311.9 | 312.7 → 322.7 | 1,153.3 → 1,153.1 |

At 50,000 rows the changes added 363 / 236 / 29 VM steps on 3.55.0 and
377 / 254 / 28 on 3.43.2 to transactions that already take millions of
steps. A separate trace of the production NOC thread with synthetic HTTP
responses measured the bulk revision statement at 226 / 239 VM steps,
respectively. The heavy statements were the seen-index update on rejection
and the staged-row cleanup and key reconciliation on publish, not the clocks.

The 50,000-row mark and reject admitted the competing mark in every trial;
publication still held the writer slot beyond its timeout in every trial.
With full date churn, the final lock was about 1.82 / 1.74 s (one run per
SQLite). WAL readers continued to see the previous committed data. The new
clock and schema pages added 8 KiB to the seeded database; in these 50,000-row
runs they added about 8 KiB / 4 KiB / 4 KiB of WAL for mark/reject/publish.
Timings vary with storage and scheduling; the VM-step budgets are the gate.
