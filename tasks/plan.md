# HELM SDL presentations

Source: [approved contract](../docs/SPEC-presentations.md). See [verification checklist](todo.md).

## Architecture

- Introduce a bounded stack of presentation descriptors in shared C. Each entry identifies its style, owner, scope, stable target, focus return point and transition timing. Feature state stays with the feature. Invalidate stale entries on navigation, not just when pane memory is reused.
- Start with the FLOOR scope path. Compute logical bounds once for RFControls drawing and hit testing. Apply an eased bottom offset within the owner's clip, restoring renderer state after each pass. Drive redraw from the existing event loop only during motion. Block click-through through the final release, including outside taps and interrupted transitions.
- Route pointer, drag, wheel, keyboard, text and Escape through the same top-layer check. Preserve drafts and IME composition. Separate transient visual dismissal from action dispatch: freeze target identity and recheck permissions, capability and busy state before a single submission.
- Move features one at a time. Replace old flags and duplicate branches as their consumers migrate. Reuse viewport and text measurement primitives; wrap and scroll long text without making a texture the size of a transcript. Read bounded windows of pack assets and prefetch visible rows only. Keep network and database semantics unchanged.

## Dependencies and risks

1. Stack with scope menu → remaining choice menus. Alerts can follow the stack independently of other menus. Goal confirmation precedes conversation actions.
2. Sheet container with quote preview → sync, Agents and LINE. Each uses different content but the same scrolling, header and dismissal rules.
3. Full-screen reader → statistics and media. Reader and sheet work can be tested independently; serialize edits to the shared event loop. Check narrow layouts, resize mid-animation, deep text, asset refresh, nested dismissal and idle redraws.
4. Verify all migrations, review staged changes, commit and push tested main. Both builds use the same C path. Never ship instrumented WASM or HTML mockups.

## Release

Use synthetic fixtures only. Run host tests and analysis, browser system cases and iOS preview checks. Resolve failures before release. Keep the existing build/noc-helm directory as rollback, stage a fresh copy of the verified build/wasm-preview, and switch only when NOC is idle. Restart only refainery-noc.service, verify served /helm/ asset hashes against the tested output and check the UI. Restore prior assets and restart if verification fails. Do not replace legacy routes or install onto a personal device. If active work blocks a restart, report it before interrupting anything.
