# FLOOR operator controls (HELM)

Extend the shared iOS/WASM client, not NOC or the coordinator. Use existing NOC grants and routes. No live writes in tests.

1. Commands: give cancellation and wrap-up distinct operation IDs. Gate replies, unmanaged prompts and addressed steering separately. Steering needs a current matching running request, unfinished selected instance and server permission. Child selection cannot cancel or wrap the tree or reopen a terminal request by reply. Only the lead can reply when FLOOR permits it. A historical branch is read-only. Confirm destructive commands and bulk read.
2. Monitoring: refresh selected request state, including pre-transcript jobs. Show budget, recovery, reasons, delivery, rollup, agent outcomes and linked delegations. Never use a title for addressing.
3. Inspection: keep managed transcripts on the live branch with automatic usage. Store presentation preferences separately from the cached head so opening a URL does not change defaults. Continue paging and fetching document pieces with the same scope. Changing scope must not show another branch's documents. Keep the previous view on failure. Keep per-card usage in context and aggregate breakdowns inline in the lead's Stats. Only ordinary Pi offers response pages.
4. List toolbar: expose Mark All Read directly, with confirmation covering all FLOOR sessions regardless of filters. Do not load or display the coordinator configuration catalog. Keep agent selection in the New Goal form.

Use source/native for network and JSON, committed SQLite projections for source/shared, and bounded row windows for rendering. Check with `make -j4 test analyze`, synthetic command and projection tests, and pinned compose iOS and WASM builds. Review with the existing list, conversation, agent and statistics controls at narrow and wide widths.
