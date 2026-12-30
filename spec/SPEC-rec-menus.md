# REC menus — approved design delta

Use one shared C presentation on iOS and WASM. The standalone HTML mockup is not a second client.

1. **rec-navigation**: News, Podcasts, YouTube, then Storage. Show unread, unplayed and unique playable local video counts respectively (not playlist occurrences or remote representations). Use the newspaper, podcast, YouTube and hard-drive symbols. Keep Now Playing in the global header only. News has Unread, All; Podcasts has Up Next (oldest first), In Progress, All. Separate built-ins, folders and subscriptions; no leading symbol or gutter for the latter two. Remove history, settings and download-management menus without losing marks or progress. Automatic podcast acquisition may use any network, subject to capacity and eligibility.
2. **rec-bulk-state**: paired read/unread and played/unplayed toolbar actions on collections. Confirm the affected count, limit to the displayed scope at its committed cursor, reject stale selections, and reconcile one shared flag through REC receipts. Preserve bookmarks. Disable no-ops.
3. **rec-storage**: distinguish This Device and REC Server. Show saved payload bytes by category and total. News is informational. Confirm removal of optional downloads only for the chosen location/category, excluding active playback. Keep metadata, marks, notes and subscriptions. Do not automatically re-fetch purged audio. Use normal authorized NOC requests and worker-owned disk access.

Build in this order (navigation, bulk state, storage). Check `make -j4 test analyze`, connected iOS/WASM builds via Podman Compose, and `npm test` in REC and NOC with isolated data. Verify the combined main after merging.
