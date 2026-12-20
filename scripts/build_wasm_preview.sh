#!/bin/sh
# Run from the client directory in the pinned emsdk Podman service.
set -eu
src=build/wasm-src
out=build/wasm-preview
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
emcc -O2 -Wall -Werror -pthread -c "$sqlite/sqlite3.c" -o "$src/sqlite.o"
emcc -O2 -std=c11 -Wall -Wextra -Werror -pthread -sUSE_SDL=2 \
  -sPTHREAD_POOL_SIZE=1 -sINITIAL_MEMORY=67108864 -sDYNAMIC_EXECUTION=0 \
  -sEXPORTED_RUNTIME_METHODS=ccall \
  -isystem "$sqlite" source/shared/main.c source/shared/store.c \
  source/shared/viewport.c source/shared/listview.c source/shared/theme.c source/shared/text_canvas.c \
  "$src/sqlite.o" -o "$out/foundry.js"
# The pinned emsdk clang is built without the analyzer. Export target headers
# so the full host Clang can analyze the WASM translation units separately.
sysroot="$(em-config CACHE)/sysroot"
mkdir -p "$src/analyzer-sysroot"
cp -R "$sysroot/include" "$src/analyzer-sysroot/"
cp source/web/index.html source/web/foundry.css source/web/boot.js source/web/noc-*.mjs "$out/"
ls "$out"
