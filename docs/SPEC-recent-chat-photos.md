# Spec Delta: Recent LINE and Messages photos — V1

Status: implemented

## Objective

Make recent photos available offline without opening each conversation. Keep older photos under HELM’s existing storage policy.

## Previous behavior

HELM downloaded standalone images when they entered view and kept them in a 2 GiB least-recently-used (LRU) cache. See [HELM’s cache invariants](SPEC.md#invariants) for the updated policy.

## New behavior

- On iOS and WASM, prefetch available, non-redacted standalone `image` attachments in LINE and Messages while connected. Include new messages, history backfill and messages already synced before the upgrade. Use the message timestamp, not the download or sync time.
- While the message is less than 60 × 24 hours old, keep its photo outside the 2 GiB eviction budget. There is no aggregate size limit for these required downloads. Only historical photos count toward 2 GiB.
- At exactly 60 days, stop background fetches and retries. Count any cached bytes toward the normal 2 GiB LRU without downloading again or deleting solely because of age. Apply the existing trim-to-90% rule on overflow. Older misses load only on demand.

## Success criteria

- A recent photo in an unopened chat becomes viewable offline after sync. Replaying history or restarting does not redownload cached bytes.
- Budget pressure evicts older photos before touching protected photos. A photo that ages out while HELM is closed enters the normal budget on the next run.
- A queued request or retry that reaches the cutoff before dispatch makes no background request. A photo first synced at or beyond the cutoff still loads when viewed.
- Redaction, loss of access and explicit cache clearing still take precedence over retention. Unsupported or unavailable originals retain existing fallback behavior.

## Boundaries

No changes to stickers, inline emoji, owned packs, non-image files, per-image safety limits or the in-memory texture cache. The window does not guarantee a download when offline or out of storage.
