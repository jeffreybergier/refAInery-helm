# floor-session — Managed Job History

An operator can read a job without first opening every child. This module owns the participant, event and recipient contracts used by the [other modules](capability-map.md). RF-SW-HELM-021 supplements, not replaces, the operator and replication rules.

## Selection and Identity

- A new managed job opens at All Agents and 2 Chat unless restoring an explicit destination or reading state. A direct agent destination stays specific. Retain tier when changing participant, and participant when changing tier. Pin All Agents and the lead above a roster searchable by agent name, number or assignment. Preserve parentage, assignment, status, duration when known and a stable job-local badge number across refresh, ordering and search. No implicit 32-agent limit.
- Use authorized, branch-linked membership, not the visible Goals query or a matching name. A nested, resumed or renamed agent must not become a new participant on redraw. Typed events carry source session, stable event and part identity, original author, relevant recipient, recorded time, kind and any delegation or return link. Never guess linkage from prose. Preserve the distinction between unknown and missing data and a genuine empty history.
- All Agents shows each logical event once. Do not duplicate assignments as child prompts, or reports as harness receipts. Keep independent events with identical time or text. The lead sees its own history plus assignment and return receipts, including returned agent identity and recorded delivery time where available. A delegate sees its own assignment, conversation and report. Preserve event groups when reversing order. Use deterministic identity tie breaks; unknown times must not fabricate a date.

## Updates and Authority

A cold selection must converge to the same result as fully warmed history. Show loading, gaps, stale and unavailable state explicitly. Preserve committed pages on failure, commit continuation and scope together, and reject obsolete work after a reset, branch, permission or job change. A previous branch must never masquerade as the new selection. Backfill is resumable and bounded, not a parallel full download per participant on each tap. Keep queued jobs with no transcript operable.

Reading selection is not a recipient. Preserve one clearly identified authorized action and target for an eligible composer. All Agents cannot broadcast. A change of participant must not copy a draft, change a queued command, grant a child run controls or turn viewing into sending. Preserve pending state, selection and retry identity by actual destination. Check authority again before dispatch. Continue to support unmanaged Pi, managed replies, addressed steering and confirmed root actions as defined in [operator controls](SPEC-floor-operator.md).

## Acceptance

Apply the [shared checks](capability-map.md), RF-SWT-HELM-012 and RF-SYST-HELM-009. Exercise `source/shared/session_model.c`, `group_history.h`, `participants.h`, `store.c` and `source/native/` replication through host session, storage and operator cases and isolated NOC journeys. Compare complete ordered identities at every tier against an independent fixture oracle after paging, reconnect, replay, removal and receipt reconciliation. Include nested delegates, two principals with the same name, reused event IDs in different sessions, two equal timestamps, missing and hidden members and late children. Check stale and denied sends, pending retry and return to an unsent draft. No changes to intake, inbox sorting, sync authority or coordinator lifecycle.
