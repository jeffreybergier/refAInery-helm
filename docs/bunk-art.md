# BUNK selector artwork

BUNK uses the fourth room in HELM's shared procedural SDL atlas. Its furniture
uses the same projection, light-facing surfaces, and floor as MESS, FLOOR,
and REC. The shipboard bunk has an enameled steel frame, a vented end panel,
under-berth lockers, and a tubular ladder. A blue guard sits below the open
upper rail. Both berths have pale pillows and contrasting quilts.
Cleanroom mirrors the projection
and uses cooler upholstery and a lighter wall; neither theme loads an image.

## Offline render check and comparison captures

`make test` builds and runs the artwork check with SDL's dummy video driver.
To run it on its own and optionally save comparison captures, use the normal
Linux host build dependencies:

```sh
make build/bunk-art-test
SDL_VIDEODRIVER=dummy build/bunk-art-test
SDL_VIDEODRIVER=dummy build/bunk-art-test \
  build/art-after-hours-normal.bmp build/art-after-hours-min.bmp \
  build/art-cleanroom-normal.bmp build/art-cleanroom-min.bmp
for name in after-hours-normal after-hours-min cleanroom-normal cleanroom-min; do
  magick "build/art-$name.bmp" "../art-$name.png"
done
```

The fixture uses the real Home draw path at the default **360 × 640** and at
**320 × 320**, the logical short-edge floor. These render the tile at
**196 × 125** and **86 × 54** respectively with the four-card layout. The
fixture takes a settled, 1× software frame in each theme with no hover,
navigation, or wall-clock animation. The check rejects an empty or REC
fallback fourth tile and looks for both separated quilt colors after the
selector's actual texture scaling. Inspect the PNGs at 1× to check the
pillows, rails, ladder, and framing against the three peers.

The fixture renders the production selector without substituting labels, but
asserts on artwork, not text. It doesn't connect to NOC or open a store. It
covers shared artwork and Linux selector composition, not iOS or WASM
rendering, module discovery, or activation.
