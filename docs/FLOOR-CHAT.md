# FLOOR conversation review

Use shared SDL on iOS and WASM, isolated NOC in acceptance, and existing authorization. Keep the legacy entry point. No change to execution, delivery semantics or agent permissions.

1. Inbox: one row per goal or standalone session. Show a meaningful preview, activity age, status and unread marker. Match child search and unread state without inserting disclosure rows. Preserve scope, creation ordering and drafts.
2. Conversation: reuse measured chat rows. Distinguish user, agent, returned reports, delegation, tools, thinking and failures by typed transcript data, never by guessing from prose. Four-line previews open the complete stored text. Keep chronological reading and existing reverse order option. Present View, Agents, Stats and More below the composer. Preserve separate agent threads, per-thread drafts, action targets and cancellation confirmation.
3. Stats: parse bounded structured data on the worker. Show recorded counts, cost, grouped activity bars, event markers, delegation durations, token ring, models, tools and agent breakdown. Toggle recorded rollup when available. Distinguish missing data from zero. Make charts inspectable without hover.
4. Verify host storage/model/geometry, browser input and rendered frames, build both iOS slices and WASM, and leave the fictional design review available. Interactive iOS verification is independent.

## Host WAL churn replay

```sh
make -j4 build/render-loop-test
SDL_VIDEODRIVER=dummy build/render-loop-test --floor-churn-profile
```

The replay uses the real preparation and paint path on a 320×568 software renderer, a grouped synthetic transcript, and a long, multi-piece report. Each 120-frame pass compares quiet scrolling with eight commits per second (REC catalog progress plus MESS traffic on a second WAL connection) or equivalent-rate local reading-anchor writes. It also sends a link tap across a commit between press and release, and another across a commit before delayed dispatch. The regular host test runs the same sequence without wall-clock pacing.

On the host, under unrelated WAL writes, preview preparation p95 fell from 10.44 ms at `4e86af9` to 0.07 ms (248 → 136 SQL statements; 672 → 112 Markdown parses). The report fell from 10.29 ms to 0.04 ms (360 → 120 statements; 384 → 0 parses). Both surfaces went from 0/2 to 2/2 taps. The preview's anchor ID/inset diverged from its quiet replay in 99/120 frames before the change and matched afterwards. The report's vertical scroll and layout frontier matched the quiet replay even before the change. These are host measurements, not device frame timings.

The FLOOR generation covers entries and metadata, document slots and transcript tiers, session/request grouping, targets and pending sends. Shared-table triggers check both old and new module ownership, including the victim of a cross-module `REPLACE` by rowid or outbox operation. Changes and their generation commit or roll back together. Startup backfills the legacy tier and repairs missing or old trigger definitions before publishing a new stamp. Reading anchors, drafts, transcript cursor-only progress and unrelated MESS/REC commits do not invalidate FLOOR.

At presentation, live and frozen views must still match the committed generation. Live views get a bounded repair; a stale frozen slide is discarded. Link and clipboard dispatch also check authority independently of rendering. Only an exact revalidated gesture can survive a relevant refresh. The host fixtures cover this with real backfill, tier changes, redaction and an outbox replacement between preparation and presentation.
