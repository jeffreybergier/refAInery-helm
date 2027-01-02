#!/bin/sh
# Run from the client directory in the pinned emsdk Podman service.
set -eu
src=build/wasm-src
out=build/wasm-preview
flags=
date=source/deps/c-dt
if [ ! -f "$date/LICENCE" ]; then
  echo 'Missing c-dt: run git submodule update --init --recursive' >&2
  exit 1
fi
if [ "${1:-}" = date-test ]; then
  out=build/wasm-date-test
  mkdir -p "$out"
  emcc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -Werror -sENVIRONMENT=node \
    -Isource/shared source/tests/helm_date_test.c "$date/dt_core.c" "$date/dt_util.c" -o "$out/helm-date.js"
  cp "$date/LICENCE" "$out/LICENSE-c-dt.txt"
  for zone in UTC0 Asia/Tokyo America/New_York Europe/Berlin Pacific/Apia; do
    printf '%s: ' "$zone"
    TZ="$zone" node "$out/helm-date.js"
  done
  exit 0
fi
if [ "${1:-}" = system-test ]; then
  # The platform object calls a test-only input hook. Never share writable
  # intermediates with a simultaneous ordinary preview build.
  src=build/wasm-system-src
  out=build/wasm-system
  flags=-DRF_SYSTEM_TEST
fi
version=3430200
hash=a17ac8792f57266847d57651c5259001d1e4e4b46be96ec0d985c953925b2a1c
mkdir -p "$src" "$out"
if [ ! -f "$src/sqlite.zip" ]; then
  curl -fLsS "https://www.sqlite.org/2023/sqlite-amalgamation-$version.zip" -o "$src/sqlite.download"
  mv "$src/sqlite.download" "$src/sqlite.zip"
fi
printf '%s  %s\n' "$hash" "$src/sqlite.zip" | sha256sum -c -
python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$src/sqlite.zip" "$src"
sqlite="$src/sqlite-amalgamation-$version"
cjson=source/deps/cJSON
if [ ! -f "$cjson/cJSON.c" ] || [ ! -f source/deps/stb/stb_image.h ]; then
  echo 'Missing dependencies: run git submodule update --init --recursive' >&2
  exit 1
fi
emcc -O2 -Wall -Werror -pthread -c "$sqlite/sqlite3.c" -o "$src/sqlite.o"
emcc -O2 -pthread -c "$cjson/cJSON.c" -o "$src/cjson.o"
emcc -O2 -std=gnu11 -Wall -Wextra -Werror -pthread -Isource/native -DRF_WEB_MEDIA $flags \
  -c source/web/noc_platform.c -o "$src/noc_platform.o"
emcc -O2 -std=gnu11 -Wall -Wextra -Werror -pthread -Isource/native -Isource/shared \
  -c source/web/media_adapter.c -o "$src/media_adapter.o"
gfx=source/deps/SDL2_gfx
for unit in SDL2_gfxPrimitives SDL2_rotozoom; do
  emcc -O2 -pthread -sUSE_SDL=2 -c "$gfx/$unit.c" -o "$src/$unit.o"
done
# HELM is served from a fixed route list; ship the notice in helm.js itself.
{ printf '/*\n'; cat "$date/LICENCE"; printf '\n*/\n'; } > "$src/c-dt-notice.js"
emcc -O2 --extern-pre-js "$src/c-dt-notice.js" -isystem "$gfx" -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pthread -sUSE_SDL=2 \
  -sPTHREAD_POOL_SIZE=4 -sDEFAULT_PTHREAD_STACK_SIZE=1048576 -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=134217728 -sABORTING_MALLOC=0 \
  -sWASM_BIGINT=1 -sEXPORTED_FUNCTIONS=_main,_malloc,_free \
  -sEXPORTED_RUNTIME_METHODS=HEAP32,HEAPU8,FS,addRunDependency,removeRunDependency,UTF8ToString \
  -isystem "$sqlite" -isystem "$cjson" -Isource/native -Isource/shared \
  $flags -DRF_NOC_CLIENT -DRF_HELM_MEDIA -DSTBI_NO_THREAD_LOCALS -DSTBI_NO_FAILURE_STRINGS \
  source/shared/markdown.c source/deps/md4c/md4c.c source/deps/md4c/entity.c \
  source/deps/c-dt/dt_core.c source/deps/c-dt/dt_util.c \
  source/shared/main.c source/shared/ui.c source/shared/store.c \
  source/shared/viewport.c source/shared/listview.c source/shared/theme.c \
  source/shared/session_model.c source/shared/text_canvas.c \
  source/native/noc_worker.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c \
  source/native/noc_media.c source/shared/media_session.c source/shared/media_store.c \
  source/native/media_worker.c source/native/media_wire.c source/native/media_catalog.c source/native/media_device.c \
  "$src/media_adapter.o" "$src/SDL2_gfxPrimitives.o" "$src/SDL2_rotozoom.o" "$src/sqlite.o" "$src/cjson.o" "$src/noc_platform.o" -o "$out/helm.js"
# The pinned emsdk clang is built without the analyzer. Export target headers
# so the full host Clang can analyze the WASM translation units separately.
sysroot="$(em-config CACHE)/sysroot"
mkdir -p "$src/analyzer-sysroot"
cp -R "$sysroot/include" "$src/analyzer-sysroot/"
rm -f "$out/foundry.js" "$out/foundry.css" "$out/foundry.wasm"
rm -f "$out"/*workspace*.mjs "$out"/workspace.html "$out"/workspace.css "$out"/noc-actions.mjs
cp source/web/index.html source/web/helm.css source/web/boot.js \
  source/web/noc-protocol.mjs source/web/noc-worker.mjs source/web/noc-storage.mjs \
  source/web/media-bridge.mjs source/web/media-http.mjs source/web/media-player.mjs source/web/media-storage.mjs "$out/"
if [ -n "$flags" ]; then
  # The observer and input adapter must never be served by ordinary HELM.
  cat source/tests/system/observe.js source/tests/system/input.js >> "$out/boot.js"
  # Loopback ports can recur in pw's persistent profile. Give each tab a
  # separate database/lock namespace, stable through document reloads only.
  sed -i 's/helm-sqlite-v1-/helm-system-${sessionStorage.helmRun || (sessionStorage.helmRun = crypto.randomUUID())}-/; /navigator.storage?.persist/d' "$out/noc-storage.mjs"
  grep -q 'helm-system-' "$out/noc-storage.mjs"
  sed -i 's/helm-media-v1-/helm-media-system-${sessionStorage.helmRun || (sessionStorage.helmRun = crypto.randomUUID())}-/' "$out/media-storage.mjs"
  grep -q 'helm-media-system-' "$out/media-storage.mjs"
fi
# Check both sides of the input hook before accepting either bundle.
for file in helm.js boot.js; do
  hook=
  if grep -qF ignoreInputFragment "$out/$file"; then hook=present; fi
  if [ "${flags:+present}" != "$hook" ]; then
    echo "Unexpected system-test input hook configuration in $out/$file" >&2
    exit 1
  fi
done
ls "$out"
