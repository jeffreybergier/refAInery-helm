# Foundry motion studies

Compare five directions in one isolated Linux SDL sketch, not a replacement client. Each needs three identifiable rooms, continuous motion, a reversible camera move, and a readable list with the same fictional MESS data. Switch styles without losing the current room. No networking, persistence, conversation detail or production theme changes.

Run `make studies`, then `build/studies`. Click a room, then the back arrow or Escape. Use the footer arrows or keys 1–5 to compare. Space pauses ambient motion. `build/studies --proof` writes a paired contact sheet to `build/studies.png`.

The rooms are projected from 3D coordinates into Cairo with hand-ordered surfaces, not a general 3D engine. The host sketch uses Cairo for fast iteration on shapes and type; it is not linked into either shipping target.
