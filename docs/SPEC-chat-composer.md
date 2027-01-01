# Chat composer

Use the same rounded field and circular paper-plane action in MESS and FLOOR on iPhone and in the browser. Keep the explicit Steer label, FLOOR tools, goals, mail and search workflows distinct. A press must use the geometry on screen. No dismiss chevron: tapping the conversation on iPhone dismisses without sending.

In MESS, keep Mark as Read on the left, independent of the joined Photo / Stamps controls next to Send. Blend disabled glyphs toward the group background. Only an explicit `sendImage` grant enables Photo. A standalone stamp or photo replaces its own button with Clear, disables the other picker and preserves the text and inline emoji draft. Selecting, reviewing and removing a photo never uploads it. Send queues just the photo, without a caption.

Choose one still JPEG, PNG or HEIC up to 8 MiB. The web opens the system chooser; iOS opens the library or offers Photo Library and Choose File where document import is available. Tap the thumbnail to review. If HEIC decoding is unavailable, confirm before sending without a preview. The profile's SQLite database owns up to 32 MiB of unsent originals. A queued photo waits for fresh authorization; a lost acknowledgement requires status lookup before any replay. Matrix acceptance does not confirm delivery by a bridge.

At 320 points, use a 44-point bar with a 36-point Read button, 164 × 36 field, 64 × 36 pair and 36-point Send disc. Without Photo the field is 192 points wide and Stamps occupies 36 points. When the focused text wraps at the **compact** width (or contains a newline), animate to a 112-point bar: 232 × 104 field, Read at top left, Send at top right and Stamps over Photo below it. Keep glyphs upright. Scroll longer text inside the editor. Deleting back to one line reverses the change. Constrain growth on short screens. Follow the keyboard on dismissal, even if interrupted. Preserve bottom pinning or a history reader's position and return to idle. No additional delay before submitting.

Verify both themes, intermediate control hits, wrap stability, interruption, drafts, sending and scrolling with `build/render-loop-test --keyboard-motion` under the SDL dummy driver. `build/backfill-test` exercises image permissions, the 8 MiB limit, 32 MiB budget, rollback, restart, lost replies, expiry, and exact echo matching. Run `node --test source/tests/browser-mess.test.mjs` against a fresh WASM build to exercise both NOC listeners, a trusted key gesture with a synthetic file result, browser decoding, IndexedDB reload and offline queueing.

## Phase 2 verification boundary

- Disposable iOS 6.0 (10A405), ARMv7, 320 × 568 points: an offline fixture build seeded a private grant for the synthetic Boiler Room and a two-color library image. Verified the privacy prompt, native library cancellation, selection, local review, removal, re-selection and one queued Photo bubble. No NOC worker or live account was connected.
- The iOS 15.6.1 Inferno fixture installed and launched but showed a black application surface. Neither modern picker path was verified there.
- A synthetic file result does not prove the browser OS dialog. RF-SYST-HELM-011 remains open until real chooser and connected loopback Matrix checks have been recorded separately on both platforms. Do not use live recipients for this test.
