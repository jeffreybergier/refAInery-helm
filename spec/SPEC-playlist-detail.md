# HELM playlist detail — V1

## Objective and acceptance criteria

On iOS and WASM, opening a YouTube playlist shows one continuous list in playlist order. Use the Mail viewport pattern: keep row data bounded, render visible rows, and never present pagination, metadata/action rows, or disclosure arrows. Show a thumbnail, up to two lines of title, channel and duration. Selecting a row never opens an item pane.

- Playable on HELM: no icon. Open the player at the exact tapped occurrence in the full locally playable queue. Preserve earlier entries, including repeated videos, and skip unavailable copies without requesting them.
- Missing on HELM, even if present on REC: `fa-cloud-arrow-down`. Ask before downloading that video only.
- Active: shared circular progress control. REC occupies 0–50%, HELM 50–100%. Animate when queued or progress is unknown. Tap to offer cancellation.
- Failed on REC or HELM: `fa-triangle-exclamation`. Show the error and offer Retry or Delete Download. Deletion clears only HELM's request/error and local data, never REC's copy. A dismissed modal does nothing.
- No playlist download action anywhere in this view. Opening, scrolling and playback never initiate video downloads.

## Implementation and boundaries

Use portable C, SDL2 and the existing SQLite store in `source/shared/`. Keep presentation and interaction in the shared client, matching `media_view.h` style, e.g. `if (result!=RF_MEDIA_OK) return;`. Keep occurrence identity distinct from video identity. Revalidate modal targets after background updates. Respect current access and action permissions. Ask before changing schema, dependencies or CI. No new browser-only UI or changes to REC acquisition policy.

## Checks

Add C regression cases in `source/tests/media_ui/` and store tests as needed. Cover long lists, state transitions and unknown progress, modal cancellation and scope, repeated occurrences, skipped items and previous navigation. Run `make -j4 test analyze` and check iOS and WASM via the repository's Podman builds with synthetic media only.
