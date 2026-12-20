# Working on refAInery-helm

Helm is the Foundry SDL2 client preview: the mobile-first shell over MESS and
FLOOR with shared scroll and composer machinery. The in-app product name stays
"Foundry" / "refAInery Lab"; this repository is the client module of the
refAInery umbrella.

## Layout

- `source/shared/` — portable C/SDL2 core (main, store, viewport, worker,
  theme, text backends for desktop/Pango and WASM/canvas)
- `source/iOS/` — iOS-only text backend (Core Text)
- `source/web/` — browser preview assets (HTML/CSS/JS)
- `source/tests/` — unit tests (store keyset, viewport cursor, worker)
- `scripts/` — iOS and WASM preview build scripts (run inside the pinned
  Podman services from `compose.yml`)
- `docs/SPEC.md` — release contract and remaining work
- `build/` — all build artifacts; gitignored, never committed

## Build and check

Host (Linux with Clang, SDL2, SQLite, PangoCairo headers):

```sh
make -j4 test analyze
```

iOS and WASM previews build through `podman compose` services only; see
README.md. The iOS build treats compiler warnings as errors for our
translation units.

## Conventions

- Keep platform-specific code out of `source/shared/`; add a sibling folder
  under `source/` instead.
- The standalone preview is deliberately synthetic. The NOC-hosted WASM
  browser increment is read-only and uses only its same-origin client API.
  Native writes remain fixture-only; do not use real targets during tests.
  See `docs/SPEC.md` for the current release boundary.