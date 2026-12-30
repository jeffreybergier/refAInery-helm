# BUNK browser integration (partial V1 evidence)

Run from HELM with sibling NOC and MESS checkouts, using the graphical `pw` session described in [SYSTEM-TESTS.md](SYSTEM-TESTS.md). Allow 1320 CSS pixels of width for the wide case. Do not run concurrent browser suites. Use only the instrumented system build; never stage it for deployment.

```sh
node --test source/tests/system/{harness,floor-sample}.test.mjs
podman compose -p bunk-ui run --rm --no-deps wasm-preview system-test
node --test --test-concurrency=1 source/tests/system/{bunk,bunk-browser}.test.mjs
```

`bunk.test.mjs` exercises the fixture independently. `services.mjs` creates ephemeral sibling NOC listeners with a synthetic hub and injected normalized rows, not a PIM store. `bunk-session.mjs` creates a random in-memory PAT, logs in through NOC's PAT store and checks the session identity. A disposable 127.0.0.2 loopback bridge supplies that cookie only upstream to the protected 127.0.0.1 listener. Browser cookies and authorization are not forwarded; no session is set in the persistent profile. The bridge translates same-origin authority and passes HELM's cache scope through unchanged. Anonymous protected requests and a mismatched cache scope must return 401 before a provider read. The authenticated context must grant BUNK. Revocation removes the disposable PAT from the in-memory loader and refreshes NOC's real PAT store. The bridge keeps forwarding the same now-invalid session cookie. The fixture test requires context and a correctly scoped BUNK read to return 401 without another provider read. No local-listener fallback, credential entry, PIM store or production configuration is involved.

`bunk-browser.test.mjs` runs seven sequential cases with the existing `withBrowser` harness. Each gets a fresh origin, session, replica and owned tab. Both readers cases close the bridge and both NOC listeners after the initial contacts list, before scrolling to the last card or entering Calendar. This proves the disconnected interactions can complete without a server, not that the background worker never attempts a retry. Links use real fragment navigation and browser history. Reload means a full navigation through `about:blank` back to the exact URL in that tab, not a synthetic redraw or a browser restart.

`continuous-agenda` uses a 320 × 548 viewport. It opens a day with two
workshops and verifies the next event three days later is already visible.
It taps a neighboring empty date, wheels to the last section, checks the
date and URL, and taps Today to return to the first event. The readers
cases also exercise calendar filters and occurrence Back while offline.

## Extended run — December 29, 2026

- Test-first: the fixture and open-card cases initially failed because the revocation control did not exist. The selector still measured 320 × 575 when the driver only set width. After the fixture and height changes, the requested Podman system-test build passed (`helm.wasm` SHA-256 `bda5fbb1f40ce02a1bf8ab664bbdcb3be2288c57fd50c006638a3c535f5b2b08`). Five harness checks, one fixture check and all six BUNK browser cases passed, none skipped. The earlier readers and links cases still pass; both readers still require the unrelated MESS attachment 403 and remain usable afterward.
- Local evidence: `build/system-tests/bunk-1798542981625/`. Each browser case saves paired synthetic canvas PNGs and JSON observations plus a `trace.json`.
- `revoked-open-card/` (`RF-SYST-BUNK-003`): the card was visible before removal of the PAT. The first observed denial was a real 401 to the browser's `/api/mess/history` request, not a BUNK fetch or a simulated disconnect. HELM then showed the session-denied notice and a sign-in link. The application canvas had no layout box, no editor remained and no fixture contact text appeared in the visible DOM, including after navigating back to the same card by fragment. Post-revocation evidence is DOM JSON, not a screenshot of the hidden test canvas.
- `copy-second-address/` (`RF-SYST-BUNK-CONTACTS-002`): after disconnect, one trusted click on the second Address row's Copy produced `Copied` and one `writeText` dispatch containing exactly `2 Example Walk\n架空町 二丁目` (the `\n` represents one newline). The existing document probe intercepted the call; this does not test the OS clipboard and needs no clipboard permissions. `document-calls.json` records the single synthetic dispatch.
- `selector-320/` (`RF-SYST-BUNK-001`): inspected `after-hours-home.png` and `cleanroom-home.png`, each 640 × 640 physical pixels for a 320 × 320 logical viewport. Each shows one readable BUNK label and two recognizable, unclipped berths. A trusted click on the miniature opened exactly Contacts then Calendar in both themes. Geometry and theme changed only inside the owned fixture tab. All browser cases use the `RF-SWT-BUNK-UI` trace range.

## Earlier run — December 29, 2026

- RED: the initial fixture assertion received 404 rather than 200. The original driver also dropped the requested fragment on full navigation, returning home. Both have focused test-harness changes.
- Final instrumented WASM SHA-256: `9d9c6ccc4462c5da92b75362c95f05265d94bd8f8b46f8c143474f7c41b36a9d`. Build passed. All nine tests passed (five existing harness checks, one fixture test, three browser cases), none skipped.
- Local evidence: `build/system-tests/bunk-1798542194381/`. Each of `readers-390/` and `readers-1320/` has 16 paired canvas PNGs and JSON observations; `links/` has nine. Each includes `trace.json` with driver checks and selected server events. The root `review.png` is a reduced montage of five wide frames, not an extra test. Future runs print their own paths.
- Actual layouts: 390 × 575 and 1320 × 575 logical pixels. `first-home` shows one BUNK tile with stacked berths. A trusted click on the miniature opened exactly Contacts then Calendar, including on re-entry. Both runs recorded a scoped BUNK GET 200 and the stock synthetic MESS media 403 before disconnect. An earlier build showed BUNK Access denied after that unrelated 403; the final rebuild retained access with the refusal still present.
- Both layouts showed `Offline · Synced copy`. The previously unseen last of 25 cards opened with `Replica note 23`; Back restored position 1033. Calendar opened on 2026-12-29. The first unseen occurrence showed `Session only 4` and its actual dates. Back restored the agenda. Hide All and Show All changed the agenda and the grid's calendar-color pixel count from 68 to 0 to 68. Back returned to the two-entry menu.
- The narrow links case restored a multilingual contact and two distinct recurring occurrence IDs by exact URL and full navigation, traversed occurrence 5 → 4 → 5 with Back/Forward, and displayed `Occurrence no longer available` for an absent ID without retaining the previous description. Canonical fragments use only routes, civil dates or opaque IDs.

Not full acceptance: no iOS, normal-size comparison in both themes, live provider, true series expansion, large multilingual inventory, exhaustive fields, OS clipboard, native restart, offline cold start, window boundaries, multi-zone checks or visibility persistence after restart. Revocation covers the open WASM card and same-document route retry, not sign-out, a cold reload after revocation, replica erasure, credential/diagnostic auditing or cross-profile isolation. A missing ID is not proof of handling an unauthorized object link. No full unrelated browser suite or StrictDoc audit was run.
