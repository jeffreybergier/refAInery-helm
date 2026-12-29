# One device-local Now Playing session

The library supplies ordered playlists. Up Next automatically selects unread episodes of active shows by ascending publication date and stable ID. Unplayed retains newest-first browsing. Manual queue actions are not exposed. Shows, folders and filtered episode lists use their displayed ordering. REC still owns listening history and resume state; legacy queue operations remain wire-compatible but do not determine Up Next or the running player. No new smart-list editor or mixed-source authoring.

At Play, freeze membership locally and start at the selected item. Keep preceding items. A standalone episode has no implicit Up Next tail. Only playable local YouTube occurrences enter the snapshot; podcast entries resolve audio on demand in order. No list edits, completion removals or remote activity can reorder the snapshot. A missing successor stays selected for retry. Preserve checkpoint admission before advancing and bounded iOS reservation. A deliberate new selection replaces the queue.

All media use one bottom row: previous, scrubber, remaining time, next, speed menu, play/pause. Up to and including 8:00 use previous (restart after five seconds) and next. Above 8:00 replace both with rotation icons seeking −30/+60 seconds. Use the same transport for external controls. Unknown duration uses queue navigation. Only known long items strictly between 10% and 90% restore a REC bookmark; preserve history, actual completion and the current paused session independently. Use the shared FLOOR choice menu for speeds from 0.5× to 3×. Keep video presentation controls and source-specific acquisition. No on-screen Stop. Done only dismisses. Reopening is not Play.

Remove the list banner. Show the existing solid Font Awesome play glyph between sync and appearance globally during actual playback and for less than 60 minutes after it ceases. Clear on stop/replacement, never extend on presentation. Keep REC's Now Playing destination as a fallback.

Validate with synthetic store, session, SDL and browser tests (ordering, live edits, checkpoint failure, resume, rate, expiry, layout), host analysis and both Podman builds. No live media requests.
