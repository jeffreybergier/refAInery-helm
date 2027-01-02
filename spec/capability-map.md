# FLOOR Conversation and Statistics — V1

Replace the managed job detail and Stats in HELM. Keep the Goals list, intake, global navigation, MESS, BUNK and REC unchanged. The approved responsive prototype is the visual reference, not a runnable dependency or an alternative client. Do not commit its private snapshot. The numbered requirements in `../refAInery-spec/requirements/` govern observable behavior; the linked documents define module acceptance.

| Module, in dependency order | Responsibility | Depends on | StrictDoc software requirements |
|---|---|---|---|
| [floor-session](SPEC-floor-session.md) | Agent ancestry, transcript links, targeting | Existing authorized NOC projections | RF-SW-HELM-001, 003, 008, 021 |
| [floor-conversation](SPEC-floor-conversation.md) | Attributed bubbles, tiers, reading and operation | floor-session | RF-SW-HELM-007, 022 |
| [floor-timeline](SPEC-floor-timeline.md) | Fixed toolbars, histogram, seeking, performance | floor-session, floor-conversation | RF-SW-HELM-020, 023 |
| [floor-statistics](SPEC-floor-statistics.md) | Job totals, inspection, sorting and return to chat | floor-session, floor-conversation, floor-timeline | RF-SW-FLOOR-200, RF-SW-HELM-010, 024 |

## Shared Contract

- One portable C11/SDL2 client. Use the repository's Compose images, SQLite projection and NOC protocol. `source/shared/` owns rendering, input, navigation and storage behavior; `source/native/` includes shared NOC worker and protocol code. Platform adapters are not a second implementation. Follow [FLOOR operator controls](SPEC-floor-operator.md), [the release contract](../docs/SPEC.md) and [presentation conventions](../docs/SPEC-presentations.md).
- Use existing types and identity conventions. For example, `int rf_group_contains(RFStore *store, const char *thread, const char *child)` takes keys, not captions or screen indexes. Use `rf_` for shared C entry points, `RF` types, two-space indentation, explicit ownership, checked lengths and defined failure states. Do not retain references into replaced snapshots.
- Always test with isolated fixtures. Ask before adding dependencies, changing an externally visible schema incompatibly, changing CI or interrupting services. Never modify saved Pi history, use real sends, expose a profile or include private data in source, logs or device fixtures. No unrelated redesign, workflow in HTML, client-side pricing fetches or new coordinator permissions.
- RF-SYS-HELM-002, 004 and 005 apply throughout. Verify both After Hours and Cleanroom at 320 × 548 logical pixels and 360, 375 and 440 pixel pane widths. Check touch, pointer, keyboard, focus, readable contrast, accessible names, safe areas, wrapped composer, resizing and adjacent panes. Compare rendered frames and hit boxes with the original responsive design. No pane-wide horizontal scroll or controls hidden behind content.

## Common Verification Commands

From `refAInery-helm`, with sibling repos and the documented build prerequisites:

```sh
make -j4 test analyze
node --test source/tests/system/{harness,floor-sample}.test.mjs
podman compose run --rm ios-preview
podman compose run --rm wasm-preview
podman compose run --rm wasm-preview system-test
node --test source/tests/system/floor-operator.test.mjs
node --test source/tests/system/scroll.test.mjs
node source/tests/system/run.mjs
(cd ../refAInery-spec && ./check)
```

Use [isolated system tests](../docs/SYSTEM-TESTS.md) sequentially. Add focused cases in `source/tests/` and `source/tests/system/` and register trace links to actual implementation and test ranges. Apply the same workflow matrix on native iOS against isolated data. Release builds alone, a trace export, host timings and the offline benchmark do not prove interaction parity. Record verified and unverified cases separately. Each module below inherits these commands and boundaries.
