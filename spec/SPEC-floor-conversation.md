# floor-conversation — Read and Operate a Job

Use the [session contract](SPEC-floor-session.md) to present the approved responsive conversation in the existing HELM pane. Replace the existing managed-job conversation, not the inbox, ordinary Pi workflow or global navigation. RF-SW-HELM-022 and the [shared checks](capability-map.md) apply.

## Reading Contract

| Control | Cumulative default content |
|---|---|
| 1 Goal | Original goal, assignments and completed reports |
| 2 Chat | Also user and agent conversation, operator messages, harness notices including budgets |
| 3 Activity | Also calls, result summaries and sizes, compactions and eligible usage |
| 4 Thinking | Also recorded thinking indicators, time and size when known, and remaining eligible usage; no private reasoning text |

Managed transcripts follow the live branch with automatic usage. The standard bottom toolbar stays below the optional composer. On the lead show Mark as Read (only enabled for an unread goal, acknowledging the whole goal), numbered tier, View and Actions (authorized Wrap Up and confirmed Cancel Goal). Delegates have only tier and View. View contains sort order, Show Errors (off by default, applies to all tiers) and reversible goal-wide Keep Forever. Preserve terminal status and saved explanations independently of tier. The active selection, tier description and counts must reflect the same scope. When a filter removes the anchor use the nearest eligible time, not an unconditional jump to the start or end.

- Agent bubbles align left; their numbered badges sit on the right. User and harness bubbles align right with YOU and HRN on the left. Label harness recipients, delegation and returned reports explicitly. A report delivered by the harness remains an agent report. Never derive identity from strings such as “Operator steering”. Badges and agent names can focus a participant without changing tier or sending.
- Use compact activity rows, timestamp, tool/model identity, failure label and size or token count where recorded. Keep previews bounded. Open the complete authorized goal, assignment, update or report in the existing inert reader, preserving formatting, long tables and selection. Close back to the same event and offset. Preserve existing safe document, link and per-response inspection behavior; do not enable active content or expose filtered parts.
- Use Title Case for displayed controls, tab names and assignment headings. Respect minor words, identifiers, `main`, acronyms and brand spellings such as refAInery and OpenRouter. This is a display transform only. Do not rewrite original content, addresses, source identifiers or copied text.
- Preserve the single status, management and monitoring controls, progress, recovery and budget information, per-target drafts, keyboard and action confirmations. The compact header must not make the composer or send action inaccessible. No new write path.

## Acceptance

Check `source/shared/chat.h`, `controls.h`, `floor_panel.h` and pane rendering/input using host render-loop and operator tests and the isolated platform journey (RF-SWT-HELM-012, RF-SYST-HELM-009). Compare both themes with the original narrow reference. Include long multilingual titles, a multiline draft, misleading role words, mixed hidden parts, empty and failed results, a returned report longer than the preview, and text with literal markup. Verify actual bubble and badge sides, safe hit bounds, reader return and unchanged text, not just the presence of labels. Recheck cancellation, wrap-up, authorized and disabled actions across state transitions and branch changes. The selected agent cannot confer new permissions.
