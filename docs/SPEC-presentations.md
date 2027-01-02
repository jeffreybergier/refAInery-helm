# Spec delta: shared SDL presentations — V1

Status: implemented in shared SDL. The host and browser suites cover behavior; native visual acceptance remains open. Inherits [SPEC.md](SPEC.md).

## Objective and boundary

Present secondary content consistently in the shared C/SDL2 client on iOS and WASM. The standalone HTML study is a visual reference only. Features supply content, action availability and callbacks. Presentation owns geometry, animation, input routing, dismissal and focus restoration. Keep ordinary navigation, inline search, the Mail message reader and draft editor, filters and nonblocking toasts outside the modal stack. Reply and forward reviews use the full-pane reader. Do not change storage, protocols, permissions or command semantics.

## Approved capability map and acceptance criteria

| Module | Responsibility and consumers | Depends on |
| --- | --- | --- |
| `presentation` | Shared lifecycle, layout, stacked layers, input and motion | — |
| `menu` | Anchored FLOOR scope, sort and transcript detail choices | `presentation` |
| `alert` | Pane-local Move to Trash and Cancel Goal confirmations | `presentation` |
| `action-sheet` | FLOOR and Pi conversation commands, Cancel Goal alert handoff and MESS attachment sources | `presentation`, `alert` |
| `sheet` | Quoted message, Sync Status, Agents and LINE pack navigation | `presentation` |
| `full-screen` | MESS and FLOOR reader, Mail review, statistics, immersive image viewer | `presentation` |

Build order: foundation, menus and alerts, action sheet, sheets and full-screen presentations. Each migration removes superseded feature-specific geometry and input paths.

### presentation

- Use After Hours and Cleanroom theme tokens. Use 16 logical units of standard padding, at least 44 for interactive row height, 4 for menu/alert/action group radii, 6 for upper sheet corners, square full screens. Shared header: **Done at upper right** whenever a Close action exists. Center header action text by rendered ink within the full hit target. On hover, show a 4-point rounded rectangle inset symmetrically around the label. Keep the full hit area and change the label color on press. Back at upper left for nested navigation; otherwise allow a secondary action there. Cancel is for abandoning an operation, not closing a reader.
- Sync Status, message readers, Mail review, statistics and photos use the main stack's 44-point navigation bar, title style and one-point bottom rule. Keep Done and optional Quote pinned. Scroll and clip the body below the rule; never move the Sync Status shell with its content.
- Animate every style up from below its presentation area to its final position, including anchored menus and centered alerts. Target 340 ms eased arrival, reverse down on dismissal. Fade dimming separately. Clip to the correct bounds and stop scheduling animation frames at rest. No stale input during transitions.
- Keep content presentations, including alerts and immersive media, inside the originating pane. Center alerts in that pane and restrict dimming and hit testing to it. Only Sync Status spans the app. On compact displays a pane fills the available screen. Recompute bounds on resize; never rely on 360-wide coordinates. Safely dismiss when the owner is replaced.
- Draw and hit-test from the same layout. Top layer owns touch, mouse, wheel, keyboard and text input within scope. Outside dismissal consumes the gesture; never activate or scroll through a covered surface. Escape dismisses the top layer safely. Restore valid underlying draft, focus and scroll position. Closing an alert cannot trigger its underlying action.

### Vertical touch motion

All panes and presentations, including Home, short lists, menus and Sync Status, should yield to a vertical pull even with zero overflow and spring back on release. Use the list's time-based coast and spring. A quick same-direction re-flick carries bounded speed; reversing or holding cancels carry. Touching a coast stops it without activating a row. Preserve independent layer positions, pinned reader controls, grabber resize, horizontal panning and player seeking. Dragging must never submit a button. Verify with synthetic timed gestures, including coalesced events and a zero-range surface.

#### Scroll audit and device checklist

| Surface | What should move | What must remain independent |
| --- | --- | --- |
| FLOOR sessions and transcript; MESS chat, Mail lists and message view; REC sources, items, article, notes and media lists; BUNK lists and details | List rows, including a short last page | Navigation, toolbar, composer and other panes |
| FLOOR and MESS expanded messages, Quote reader, Mail review | Document body, including while layout extends | Done, Quote, Queue, underlying conversation or draft |
| Statistics | Dashboard content | Header and scope controls |
| Agents, LINE catalog and assets, goal selectors, popup choices | Rows move by pixels, including partially visible rows | Grabber, header, footer, catalog position on Back |
| Sync Status | Status rows and actions, including overflow on short displays | Shell, title, separator and Done; dragging across a disclosure never opens it |
| Photo | Image inside clipped viewer | Header and Done |
| Home, actions, quote summary, alerts, video and player | Elastic displacement even without overflow | No activation on drag; player scrubber still seeks |

On a compact phone and in a multi-pane layout, pull both ways on fitting content, flick three times in one direction mid-list, reverse, catch a coast, then tap again. Verify that the first tap stops motion and only the second activates. Repeat across a pane boundary, dismiss, and check the underlying position. Horizontal document and pane drags remain separate from vertical kinetics.

### menu

Anchor above or below the control with no dimming, a visible check on selected rows and scrollable overflow. Single choices apply and dismiss; multiple choices toggle in place. Support disabled rows, commands, separators, optional section titles and icons. Outside tap and Escape dismiss. Arrow keys navigate and Return chooses an enabled row.

### alert

Center a compact title, explanation and actions on a dim backdrop. Stack actions if horizontal labels do not fit. Use Cancel / Move to Trash and Keep Running / Cancel Goal. Emphasize the destructive verb with danger styling. Ignore outside taps. Escape cancels; Return never implicitly confirms destruction. Replace the toolbar confirmation and five-second re-tap. Revalidate the original target, capabilities and busy state before dispatch. One explicit confirmation submits at most once.

### action-sheet

Bottom-align within the originating pane at every width, with 12-unit side and bottom margins. Use full-width 46-unit action rows. Reserve 44 units for an optional heading only when present. FLOOR goal status sheets start directly with the first action. Keep the separate **Dismiss** row pinned below an 8-unit gap. Scroll overflowing commands independently of the heading and Dismiss. Center action labels horizontally by rendered ink, including checked options and alert buttons. Dim the pane behind the sheet. Outside tap and Escape dismiss without invoking a command. Selecting Cancel Goal presents the confirmation alert, not a command submission. Anchored choice menus and confirmation-specific cancellation labels remain distinct.

### sheet

Bottom-align pane sheets at all widths, with square lower corners. Keep the width-constrained application-wide Sync Status centered on wide displays. Tapping the grabber or releasing a resize drag animates the top edge between medium and large over 340 ms, keeping the bottom and backdrop fixed. Support fit, medium, large and expandable heights, pinned header and optional footer, independently scrolling content, and configurable outside/swipe dismissal. Show a grabber for draggable sheets. Fit quotes and Sync Status; allow Agents and LINE to expand. Preserve quote thread navigation, agent selection and read-only sync disclosures. LINE Back restores catalog position; Done exits the picker. All packs and grid assets must be reachable, including beyond one loaded window. Selection attaches without sending. Keep import explicit. Preserve loading, empty and failure feedback.

### full-screen

Fill the presentation area without inset edges. Scroll expanded text continuously rather than paging; Quote belongs on the left when available. Mail reviews show the account and canonical preview in a separate scrollable snapshot, leaving the underlying draft and message position intact. Done or Escape invalidates the review and returns to editing without sending. The pinned Queue action alone submits the reviewed token. Retain statistics interactions and media aspect fit. Immersive media may hide chrome but must provide a discoverable dismissal. No outside dismissal.

## Verification

Follow the existing `RFControls` draw/query convention in `source/shared/controls.h`, e.g. `rf_header_action(pass, ELEM_CLOSE_TEXT, done_box, "Done", 0);`. Exercise geometry, input interception, transitions, restoration and guarded actions in `source/tests/render_loop_test.c`. Update modal journeys in `source/tests/system/` without changing ordinary navigation assertions. Check compact and multi-column layouts in both themes with synthetic data. From the HELM root run:

```sh
make -j4 test analyze
podman compose run --rm ios-preview
podman compose run --rm wasm-preview
```

Exercise both previews according to `docs/SYSTEM-TESTS.md` and the README; report any unverified target. Never use live mail or goals for destructive tests.
