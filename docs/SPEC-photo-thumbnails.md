# HELM local chat thumbnails

A thumbnail is a versioned derivative of one immutable cached MESS photo payload. It has no separate TTL, LRU, user-visible download, retry budget or network request. Reuse the authorized full image for the viewer. Read the thumbnail first in a bubble, touching the parent LRU; on a miss or bad thumbnail, decode the parent locally. Preserve transparency. Do not duplicate images already within the 384 px long-edge limit.

- New downloads reuse the validation decode. Existing cached photos are indexed once without loading blobs and processed one at a time during idle periods, including offline. Failed or stale work must never replace the parent or resurrect evicted bytes.
- Count both byte lengths against the parent. Recent photos remain uncapped; at 60 days the pair moves into the historical 2 GiB LRU without a copy or age reset. Eviction, replacement, clear or lost access removes the derivative in the same transaction as the last reference to its full payload. A preview read requires its own current message authorization even when bytes are shared.
- Exercise migration, aging, access, replacement, rollback, clearing, shared payloads, stale work, corruption fallback, LRU and viewer fidelity in shared C. Verify iOS and WASM; no changes to MESS or NOC protocols.
