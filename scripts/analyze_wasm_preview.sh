#!/bin/sh
set -eu
src=build/wasm-src
sysroot="$src/analyzer-sysroot"
sqlite="$src/sqlite-amalgamation-3430200"
for unit in main ui store viewport listview theme markdown text_canvas; do
  clang --analyze --target=wasm32-unknown-emscripten --sysroot="$sysroot" \
    -Xanalyzer -analyzer-werror -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pthread \
    -isystem "$sysroot/include/SDL2" -isystem "$sysroot/include/compat" \
    -isystem "$sqlite" -isystem source/deps/SDL2_gfx -DRF_NOC_CLIENT -Isource/native -Isource/shared \
    "source/shared/$unit.c" -o "$src/$unit.plist"
done
clang --analyze --target=wasm32-unknown-emscripten --sysroot="$sysroot" \
  -Xanalyzer -analyzer-werror -std=gnu11 -Wall -Wextra -Werror -pthread \
  -Isource/native source/web/noc_platform.c -o "$src/noc_platform.plist"
