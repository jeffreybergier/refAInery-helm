# HELM browser client

NOC serves HELM directly at `/` on both listeners. The protected listener requires
normal sign-in; only the dedicated loopback listener is PAT-free. Stage the tested
bundle under `build/noc-helm/` and restart NOC when idle. Use isolated fixtures
for write tests, never live providers.

## HELM links (RF-SYS-HELM-003)

Copy the address bar after selecting an object. The connected WASM client uses `/#/` so the destination is not sent in the HTTP request for the application shell. The shared client resolves the fragment through authorized NOC reads. An invalid, denied or missing destination reports “Link unavailable”; possession of a link never grants access. Use a different browser profile or close the first tab before opening another copy in the same profile: the existing single-writer cache lock still applies.

| Fragment after `#` | Identity |
| --- | --- |
| `/`, `/mess`, `/mess/mail`, `/floor` | Home, MESS, Mailboxes and FLOOR |
| `/mess/chats`, `/mess/line`, `/mess/messages` | All Chats, LINE and Messages respectively |
| `/mess/chats/<room>[/<event>]` | Conversation or selected Matrix event |
| `/mess/threads/<room>/<root>[/<reply>]` | Thread or reply reader |
| `/mess/mail/<account>[/<mailbox>[/<id>]]` | Account, mailbox or message placement |
| `/floor?scope=progress`, `/floor?scope=managed`, `/floor?scope=pi`, `/floor?scope=all` | In Progress, Managed Sessions, Pi Sessions and All Sessions |
| `/floor/jobs/<request>`, `/floor/runs/<run>`, `/floor/sessions/<session>` | Job (including queued), run or individual session |
| `/floor/sessions/<lead>/stats` | Managed goal Statistics, scoped to all agents |
| `/floor/entries/<session>/<tier>/<card>` | Source session, projection tier and source line with within-line ordinal |

Identifiers containing only ASCII letters, digits, `_`, `-` and `.` are literal. Otherwise the **entire** identifier is `~` followed by unpadded Base64url of its UTF-8 bytes: `a/b` becomes `~YS9i`. No percent escapes or padding. This is reversible encoding, not secrecy. Do not share a link with someone who should not see its identifiers. Never include credentials or content. Inbox shortcuts use the same canonical URLs as the full Mailboxes browser. Opening an external mail link resolves its account and folder through that browser. Mail links name a placement, not a subject or Internet Message-ID; moving or deleting a placement can invalidate its link. Transcript coordinates are scoped to the source projection, not a local row or page. Transient controls, drafts and unsent outbox items do not acquire source identities.

FLOOR keeps the collection in the fragment, after the path: `#/floor/jobs/request-123?scope=progress`. The same suffix applies to runs, sessions and entries. Reload and browser traversal restore the parent collection even if the selected goal has since left it. The parameter does not filter source resolution or change access. Bare `#/floor` opens the menu; unqualified object links open under All Sessions. Unknown or repeated options are invalid. Collection search and sort are not encoded. Managed transcripts carry `tier`, `order` and `errors`; opening a link does not change saved preferences.

Statistics carries the lead's presentation as return context. For example, `#/floor/sessions/<lead>/stats?scope=managed&tab=agents&sort=duration` opens the duration ranking. Overview and Usage have no sort. Tools supports `calls` and `errors`; Agents adds `cost`, `tokens`, `duration` and `timeline`. Changing tabs or sorting replaces the current history entry. Opening a delegate from Agents adds `sort` and `fromStats=<delegate-session-key>` to its transcript, descendant and card links. Back returns through visited descendants to the ranking, then the lead. Without `fromStats`, session links restore the ordinary parent chain. Only verified same-job ancestors are accepted.

History follows explicit selection and dismissal, not scrolling. Opening a selection takes precedence over the saved reading position. Browser history is a platform adapter; native OS link registration is out of scope.

## Verification work

- Verify FLOOR intake, read receipts, managed/ordinary continuity, branches, paging and status, and each command against real module code with isolated fixtures, including lost responses and revocation. Verify MESS rich content and mail actions the same way. Do not infer delivery from a Matrix acceptance or a queued mail receipt.
- Run `node --test source/tests/{browser-mess.test,noc_browser_test}.mjs` with isolated data. Verify shared Mail, Config and review/queue workflows. Synthetic composition is **not** native IME acceptance.
- Manually test native Japanese IME candidate confirmation, editing and cancellation in every composer, including during live updates. Test keyboard/focus and spoken labels/statuses with actual screen readers; test at narrow and zoomed widths and verify the composer does not obscure content.
- Verify two-tab credential changes, storage/cursor recovery, client state retention, fragment navigation and reload. The browser mirrors SQLite files in IndexedDB. Test cold and warm startup with realistic databases: MEMFS currently holds the entire local file image in memory. Native parity, full workflow verification, and requirements trace enrollment are separate open items.
