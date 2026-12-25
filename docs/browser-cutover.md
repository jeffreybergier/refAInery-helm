# HELM browser rollout and cutover

## Decision for this increment

Keep the NOC legacy UI as the production default. The `/helm/` SDL client and `/helm/workspace.html` share a bundle but use separate workers. The workspace uses native HTML controls for keyboard, assistive-technology and platform text input. NOC is the only service endpoint. Stage the complete bundle under `build/noc-helm/` to serve both clients. The trusted loopback workspace is always read-only. Leave `REFAINERY_NOC_FOUNDRY_WRITES` unset except on an explicitly approved test or canary listener. The isolated browser fixture does not call production providers or services.

## Proposed compatibility contract (not installed)

| Existing entry | After acceptance |
| --- | --- |
| `/`, `/sessions` | HELM Sessions. Keep the old entries as redirects, preserving any supported filter. |
| `/sessions/<key>` | Open the same authorized transcript. Translate only supported saved-branch/tier/order parameters; handle stale keys and invalid parameters explicitly. |
| `/goals`, `/?tab=desk` | Open HELM Sessions with intake settings visible and focus at the goal composer. Do not submit anything on navigation. |
| `/config` | Open HELM Config; preserve supported section anchors. |
| Existing MESS and mail links | Preserve entry points and authorized conversation/message addressing. Do not forward credentials or arbitrary query parameters. |
| `/api/*`, PAT-free local listener and CLI | No UI routing changes. |

The redirects are deferred until deep links are implemented and verified. Rollback should be a routing-only change back to the legacy application without changing or discarding any NOC/module records or resending uncertain operations.

## Acceptance gates

- Verify FLOOR intake, read receipts, managed/ordinary continuity, branches, paging and status, and each command against real module code with isolated fixtures, including lost responses and revocation. Verify MESS rich content and mail actions the same way. Do not infer delivery from a Matrix acceptance or a queued mail receipt.
- Run `node --test source/tests/browser-mess.test.mjs` and `node scripts/test_browser_noc.mjs ../refAInery-noc build/wasm-preview`. The latter uses isolated fixture writes and checks keyboard submission, synthetic composition suppression, durable retry after reload, chat, inert mail, review/queue, Config, and revocation. Synthetic composition is **not** native IME acceptance.
- Manually test native Japanese IME candidate confirmation, editing and cancellation in every composer, including during live updates. Test keyboard/focus and spoken labels/statuses with actual screen readers; test at narrow and zoomed widths and verify the composer does not obscure content.
- Verify two-tab credential changes, storage/cursor recovery, client state retention, URL compatibility, and rollback. The browser projection still uses IndexedDB; it is not the planned persistent SQLite backend. Native parity, full workflow verification, and requirements trace enrollment are separate open items.

No default-route switch or legacy-page retirement is authorized by the fixture checks alone.
