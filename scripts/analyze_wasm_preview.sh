#!/bin/sh
set -eu
src=build/wasm-src
sysroot="$src/analyzer-sysroot"
sqlite="$src/sqlite-amalgamation-3430200"
for source in source/shared/main.c source/shared/ui.c source/shared/store.c source/shared/viewport.c \
  source/shared/listview.c source/shared/theme.c source/shared/markdown.c source/shared/text_canvas.c \
  source/shared/media_session.c source/shared/media_store.c source/native/noc_worker.c \
  source/native/noc_sync.c source/native/noc_outbox.c \
  source/deps/c-dt/dt_core.c source/deps/c-dt/dt_util.c \
  source/native/media_worker.c source/native/media_wire.c source/native/media_catalog.c source/native/media_device.c; do
  unit=$(basename "$source" .c)
  clang --analyze --target=wasm32-unknown-emscripten --sysroot="$sysroot" \
    -Xanalyzer -analyzer-werror -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pthread \
    -isystem "$sysroot/include/SDL2" -isystem "$sysroot/include/compat" \
    -isystem "$sqlite" -isystem source/deps/SDL2_gfx -isystem source/deps/cJSON \
    -DRF_NOC_CLIENT -DRF_HELM_MEDIA -Isource/native -Isource/shared \
    "$source" -o "$src/$unit.plist"
done
for unit in noc_platform media_adapter; do
  clang --analyze --target=wasm32-unknown-emscripten --sysroot="$sysroot" \
    -Xanalyzer -analyzer-werror -std=gnu11 -Wall -Wextra -Werror -pthread \
    -DRF_WEB_MEDIA -Isource/native -Isource/shared "source/web/$unit.c" -o "$src/$unit.plist"
done
