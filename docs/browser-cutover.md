# HELM browser rollout and cutover

## Decision for this increment

The permanent desktop client is `/helm/`, the WASM build of the iOS SDL application. The standalone HTML workspace is retired. Keep the legacy NOC interface as the default until the acceptance gates below pass. Stage the tested bundle under `build/noc-helm/` and restart NOC when idle. NOC remains the only endpoint and applies normal authorization on both listeners. Never use live providers for write tests.

## HELM links (RF-SYS-HELM-003)

Copy the address bar after selecting an object. The connected WASM client uses `/helm/#/` so the destination is not sent in the HTTP request for the application shell. The shared client resolves the fragment through authorized NOC reads. An invalid, denied or missing destination reports “Link unavailable”; possession of a link never grants access. Use a different browser profile or close the first tab before opening another copy in the same profile: the existing single-writer cache lock still applies.

| Fragment after `#` | Identity |
| --- | --- |
| `/`, `/mess`, `/mess/chats`, `/mess/mail`, `/floor` | Home and module lists |
| `/mess/chats/<room>[/<event>]` | Conversation or selected Matrix event |
| `/mess/threads/<room>/<root>[/<reply>]` | Thread or reply reader |
| `/mess/mail/<account>[/<mailbox>[/<id>]]` | Account, mailbox or message placement |
| `/floor/jobs/<request>`, `/floor/runs/<run>`, `/floor/sessions/<session>` | Job (including queued), run or individual session |
| `/floor/entries/<session>/<tier>/<card>` | Source session, projection tier and source line with within-line ordinal |

Identifiers containing only ASCII letters, digits, `_`, `-` and `.` are literal. Otherwise the **entire** identifier is `~` followed by unpadded Base64url of its UTF-8 bytes: `a/b` becomes `~YS9i`. No percent escapes or padding. This is reversible encoding, not secrecy. Do not share a link with someone who should not see its identifiers. Never include credentials or content. Mail links name a placement, not a subject or Internet Message-ID; moving or deleting a placement can invalidate its link. Transcript coordinates are scoped to the source projection, not a local row or page. Transient controls, drafts and unsent outbox items do not acquire source identities.

History follows explicit selection and dismissal, not scrolling. Opening a selection takes precedence over the saved reading position. Browser history is a platform adapter; native OS link registration is out of scope. The legacy paths below are separate from these links.

## Proposed compatibility contract (not installed)

| Existing entry | After acceptance |
| --- | --- |
| `/`, `/sessions` | HELM Sessions. Keep the old entries as redirects, preserving any supported filter. |
| `/sessions/<key>` | Open the same authorized transcript. Translate only supported saved-branch/tier/order parameters; handle stale keys and invalid parameters explicitly. |
| `/goals`, `/?tab=desk` | Open HELM Sessions with intake settings visible and focus at the goal composer. Do not submit anything on navigation. |
| `/config` | Open HELM Config; preserve supported section anchors. |
| Existing MESS and mail links | Preserve entry points and authorized conversation/message addressing. Do not forward credentials or arbitrary query parameters. |
| `/api/*`, PAT-free local listener and CLI | No UI routing changes. |

The redirects remain deferred until legacy compatibility and the cutover gates are verified. Rollback should be a routing-only change back to the legacy application without changing or discarding any NOC/module records or resending uncertain operations.

## Acceptance gates

- Verify FLOOR intake, read receipts, managed/ordinary continuity, branches, paging and status, and each command against real module code with isolated fixtures, including lost responses and revocation. Verify MESS rich content and mail actions the same way. Do not infer delivery from a Matrix acceptance or a queued mail receipt.
- Run `node --test source/tests/{browser-mess.test,noc_browser_test}.mjs` with isolated data. Verify shared Mail, Config and review/queue workflows before retiring their legacy equivalents. Synthetic composition is **not** native IME acceptance.
- Manually test native Japanese IME candidate confirmation, editing and cancellation in every composer, including during live updates. Test keyboard/focus and spoken labels/statuses with actual screen readers; test at narrow and zoomed widths and verify the composer does not obscure content.
- Verify two-tab credential changes, storage/cursor recovery, client state retention, URL compatibility, and rollback. The browser mirrors SQLite files in IndexedDB. Test cold and warm startup with realistic databases: MEMFS currently holds the entire local file image in memory. Native parity, full workflow verification, and requirements trace enrollment are separate open items.

No default-route switch or legacy-page retirement is authorized by the fixture checks alone.
