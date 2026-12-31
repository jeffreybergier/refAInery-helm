# Recent chat photos

[Approved policy](../../docs/SPEC-recent-chat-photos.md) · [Verification](todo.md)

Use the existing shared C asset queue and compressed SQLite payloads. Classify a recent photo separately from historical originals and owned LINE packs. Index the cutoff derived from message time. Seed eligible existing messages on upgrade and apply the same rule when history commits. Retain bytes, last use, access checks and retry deadlines across replay.

Before dispatch and during idle polling, retire elapsed protection, cancel pending downloads and trim only the historical cache. Do not copy blobs or scan message history on each poll. Keep foreground fetches and explicit clears working. No new network API or UI. Large recent sets can exhaust device or browser storage; retain existing per-file safety and retry behavior.
