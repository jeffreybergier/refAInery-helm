# Working on refAInery-helm

HELM is the permanent SDL2 client for iOS and the browser over MESS, FLOOR and REC.
Use refAInery as the product and iOS display name. Show HELM above the
wordmark with AI in the theme accent. Module labels are uppercase. Reserve
preview labels for synthetic builds. Preserve installed app, Keychain, URL
scheme, cache and storage identities across branding changes.

## Platform parity

Maintain one application. WASM is the permanent desktop client and successor
of the legacy NOC interface, not a separate workspace or temporary preview.
Keep presentation, navigation, business rules, capability checks, protocols,
SQLite schema, replication and outbox behavior in shared C. Limit platform
adapters to transport, storage, text, input and lifecycle. Never add a second
HTML workflow or a preview-only write gate. Use normal NOC authorization.
Test changes on both targets; record any unverified target or unavoidable
platform exception. Serve HELM directly at `/` without alternate application routes.

## Layout

- `source/shared/` — portable C/SDL2 core (main, store, viewport, worker,
  theme, text backends for desktop/Pango and WASM/canvas)
- `source/iOS/` — iOS adapters, including Core Text
- `source/Mac/` — native Mac preview and AppKit text backend
- `source/native/` — shared C NOC worker, protocol and media code (historical path), plus the native profile and HTTP adapters
- `source/web/` — browser bootstrap, storage and HTTP adapters; do not add workflow or protocol interpretation here
- `source/tests/` — unit tests (store keyset, viewport cursor, worker)
- `scripts/` — iOS and WASM preview build scripts (run through the Podman
  services in `compose.yml`)
- `docs/SPEC.md` — release contract and remaining work
- `build/` — all build artifacts; gitignored, never committed

## Build and check

Host (Linux with Clang, SDL2, SQLite, PangoCairo headers):

```sh
make -j4 test analyze
```

iOS, Mac and WASM previews build through `podman compose`; see README.md.
The Apple builds use the prebuilt Altivec `latest` image by default. The iOS build treats compiler warnings as errors for our
translation units.

## Conventions

- Keep platform-specific code out of `source/shared/`; add a sibling folder
  under `source/` instead.
- Keep standalone previews synthetic. Connected builds may access only NOC's
  client API under the conditions in `docs/SPEC.md`; use isolated NOC data for tests.
