#!/bin/sh
# Run from the client directory in the pinned emsdk Podman service.
set -eu
src=build/wasm-src
out=build/wasm-preview
flags=
if [ "${1:-}" = system-test ]; then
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
cjson="$src/cjson-1.7.19"
mkdir -p "$cjson"
fetch_cjson() {
  file=$1 digest=$2
  if [ ! -f "$cjson/$file" ]; then
    curl -fLsS "https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.19/$file" -o "$cjson/$file.download"
    printf '%s  %s\n' "$digest" "$cjson/$file.download" | sha256sum -c -
    mv "$cjson/$file.download" "$cjson/$file"
  fi
  printf '%s  %s\n' "$digest" "$cjson/$file" | sha256sum -c -
}
fetch_cjson cJSON.c 298581a04a36c0165da4b0aade235c23088cb2faa58651d720ea2f3706ed0b0d
fetch_cjson cJSON.h 25b0145150d500498e4d209cec69c18c42cf818bffcc54690be3b895a2a16dee
emcc -O2 -Wall -Werror -pthread -c "$sqlite/sqlite3.c" -o "$src/sqlite.o"
emcc -O2 -pthread -c "$cjson/cJSON.c" -o "$src/cjson.o"
emcc -O2 -std=gnu11 -Wall -Wextra -Werror -pthread -Isource/native \
  -c source/web/noc_platform.c -o "$src/noc_platform.o"
emcc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pthread -sUSE_SDL=2 \
  -sPTHREAD_POOL_SIZE=1 -sINITIAL_MEMORY=67108864 \
  -sEXPORTED_RUNTIME_METHODS=HEAP32,HEAPU8,FS,addRunDependency,removeRunDependency \
  -isystem "$sqlite" -isystem "$cjson" -Isource/native -Isource/shared \
  $flags -DRF_NOC_CLIENT -DSTBI_NO_THREAD_LOCALS -DSTBI_NO_FAILURE_STRINGS \
  source/shared/main.c source/shared/ui.c source/shared/store.c \
  source/shared/viewport.c source/shared/listview.c source/shared/theme.c \
  source/shared/session_model.c source/shared/text_canvas.c \
  source/native/noc_worker.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c \
  source/native/noc_media.c \
  "$src/sqlite.o" "$src/cjson.o" "$src/noc_platform.o" -o "$out/foundry.js"
# The pinned emsdk clang is built without the analyzer. Export target headers
# so the full host Clang can analyze the WASM translation units separately.
sysroot="$(em-config CACHE)/sysroot"
mkdir -p "$src/analyzer-sysroot"
cp -R "$sysroot/include" "$src/analyzer-sysroot/"
rm -f "$out"/*workspace*.mjs "$out"/workspace.html "$out"/workspace.css "$out"/noc-actions.mjs
cp source/web/index.html source/web/foundry.css source/web/boot.js \
  source/web/noc-protocol.mjs source/web/noc-worker.mjs source/web/noc-storage.mjs "$out/"
if [ -n "$flags" ]; then
  # The observer and input adapter must never be served by ordinary HELM.
  cat source/tests/system/observe.js source/tests/system/input.js >> "$out/boot.js"
  # Loopback ports can recur in pw's persistent profile. Give each tab a
  # separate database/lock namespace, stable through document reloads only.
  sed -i 's/helm-sqlite-v1-/helm-system-${sessionStorage.helmRun || (sessionStorage.helmRun = crypto.randomUUID())}-/; /navigator.storage?.persist/d' "$out/noc-storage.mjs"
  grep -q 'helm-system-' "$out/noc-storage.mjs"
fi
ls "$out"
