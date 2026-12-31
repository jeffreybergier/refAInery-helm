# Live chat motion

Scope: shared HELM detail panes for MESS and FLOOR. No protocol changes or new platform UI.

- After the initial paint, new bubbles in a chronological conversation pinned to the bottom enter from below the composer over 250 ms. Existing content moves only as much as necessary. Backfill, edits, echo replacement, navigation, reverse order and reading history must not trigger an entrance.
- Keep time and text layout independent of delivery status. Pending sends sit 28 points left of their destination with a muted tint and static Font Awesome hourglass. Over 180 ms ease right, restore color and fade the icon on acceptance, including during entrance. Definite failure stays left with a red tint and warning triangle. An unknown outcome is distinct and not actionable.
- The failed bubble and icon open one Retry/Delete/Cancel dialog. Validate the same operation, conversation, state and retry authority at confirmation. Reuse the saved intention; never replay an uncertain standalone prompt. Delete only the failed local send and its intention, atomically. Fade and collapse over 200 ms. Idle panes schedule no extra frames.

Verification: exercise the shared renderer with synthetic SQLite conversations, controlled motion samples, real hit targets and transactional outbox tests. Run `make -j4 test analyze`, `podman compose run --rm wasm-preview` and `podman compose run --rm ios-preview`.
