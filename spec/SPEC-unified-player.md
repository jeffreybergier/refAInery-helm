# One device-local Now Playing session

The library supplies ordered playlists. Up Next is the existing synchronized, manually ordered podcast playlist with automatic removal on completion. Shows, folders and filtered episode lists use their displayed ordering. REC still owns listening history and resume state; the wire's queue operations edit Up Next, never the running player. No new smart-list editor or mixed-source authoring.

At Play, freeze membership locally and start at the selected item. Keep preceding items. A standalone episode has no implicit Up Next tail. Only playable local YouTube occurrences enter the snapshot; podcast entries resolve audio on demand in order. No list edits, completion removals or remote activity can reorder the snapshot. A missing successor stays selected for retry. Preserve checkpoint admission before advancing and bounded iOS reservation. A deliberate new selection replaces the queue.

Both types use one session, player, queue position, previous/next, time skips, play/pause, scrubber, elapsed/remaining and speed control (0.5–3× where supported). Keep video presentation controls and source-specific acquisition, skips and progress policies. No on-screen Stop. Done only dismisses. Reopening is not Play.

Remove the list banner. Show the existing solid Font Awesome play glyph between sync and appearance globally during actual playback and for less than 60 minutes after it ceases. Clear on stop/replacement, never extend on presentation. Keep REC's Now Playing destination as a fallback.

Validate with synthetic store, session, SDL and browser tests (ordering, live edits, checkpoint failure, resume, rate, expiry, layout), host analysis and both Podman builds. No live media requests.
