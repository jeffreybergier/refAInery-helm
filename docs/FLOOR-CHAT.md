# FLOOR conversation review

Use shared SDL on iOS and WASM, isolated NOC in acceptance, and existing authorization. Keep the legacy entry point. No change to execution, delivery semantics or agent permissions.

1. Inbox: one row per goal or standalone session. Show a meaningful preview, activity age, status and unread marker. Match child search and unread state without inserting disclosure rows. Preserve scope, creation ordering and drafts.
2. Conversation: reuse measured chat rows. Distinguish user, agent, returned reports, delegation, tools, thinking and failures by typed transcript data, never by guessing from prose. Four-line previews open the complete stored text. Keep chronological reading and existing reverse order option. Present View, Agents, Stats and More below the composer. Preserve separate agent threads, per-thread drafts, action targets and cancellation confirmation.
3. Stats: parse bounded structured data on the worker. Show recorded counts, cost, grouped activity bars, event markers, delegation durations, token ring, models, tools and agent breakdown. Toggle recorded rollup when available. Distinguish missing data from zero. Make charts inspectable without hover.
4. Verify host storage/model/geometry, browser input and rendered frames, build both iOS slices and WASM, and leave the fictional design review available. Interactive iOS verification is independent.
