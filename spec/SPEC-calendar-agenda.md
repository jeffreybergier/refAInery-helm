# Spec Delta: BUNK continuous calendar agenda

Status: approved · Inherits [BUNK V1](../docs/SPEC.md#bunk-v1). Revises the selected-day behavior of RF-SYS-BUNK-CALENDAR-001 and clarifies empty days in RF-SYS-BUNK-CALENDAR-003.

## Objective

Let someone browse upcoming and past events in one continuous agenda while keeping the month grid and the list in sync. Leave enough space to compare events on an iPhone 5 without hiding the month.

## Previous behavior

Calendar filtered the agenda to one date. Choosing another date replaced the list. On a 320 × 548 point screen, the previous five-week layout started the agenda at y=406, leaving 142 points for 86-point rows. A six-week month left 94 points.

## New behavior and acceptance criteria

- Open on today, or the date in an explicit calendar link. Keep one chronological list for the complete local replica (12 civil months back through 24 ahead). Include all visible calendars, with no page controls, load-more actions or month boundaries that stop scrolling. Make date sections unmistakable and keep the current date heading visible.
- Retain day membership, source identity, all-day-first ordering, time ranges, recurrence and location. A multi-day event appears on each day it overlaps, excluding an exclusive midnight end. Keep simultaneous events separate and resolve taps to the right occurrence and day.
- Selecting a grid date, Today, an adjacent-month date or a month/year destination immediately selects it and smoothly scrolls to the beginning of its section. A long jump takes bounded time, not one animation per day. The last date can align at the top. A new tap retargets the animation; direct scrolling cancels it immediately.
- Skip runs of empty days while browsing. For an explicitly selected empty date, show a compact dated “No events” row in chronological position with later events below. Keep it selected until the user moves away, without a jump when the temporary row disappears. Distinguish all calendars hidden, no visible events anywhere and dates outside synced coverage. Never imply that unsynced dates are empty.
- During drag, wheel and inertial scrolling, highlight the day at the top of the agenda, including while partway through a long day. Animate the highlight between cells; change the month automatically across boundaries. Keep today visually distinct. Do not animate back toward the old day during a user scroll, chase intermediate dates during a programmatic jump, or create a history entry per crossed date. Respect disabled animations.
- On a portrait iPhone 5, combine the month controls into one row, shorten weekday and week rows, and keep seven columns, full weeks, adjacent dates and event dots. Reserve at least 230 of the 548 usable points for the agenda below its heading, including six-week months. Show at least two complete events and aim for three typical same-day events. Keep all controls tappable without clipping. Changing the displayed month must not shift the agenda under the user's finger.
- Restore the date and within-day position after inspecting an occurrence or changing local settings. Reconcile the visible anchor across calendar visibility changes, resize, and replica updates. Preserve offline use, denial cleanup and profile separation.

## Boundaries and verification

Shared HELM iOS and WASM behavior only. Preserve bounded memory and visible-row rendering even for 6,000 events in one day. No upstream writes, new sync window, provider changes, or editing functionality. Existing preferences and occurrence links remain valid.

Verify on the host with `make -j4 test analyze`, in the isolated Chromium BUNK fixture and on the disposable iPhone 5 VM using [the iOS fixture](../docs/bunk-ios.md). Exercise sparse and dense agendas, month/year boundaries, first/last dates, interrupted and disabled animations, filtering, detail Back, and 320 × 548, landscape and wide layouts. Compare both themes.
