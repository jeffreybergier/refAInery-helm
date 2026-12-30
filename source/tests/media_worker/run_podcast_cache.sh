#!/bin/sh
# Standalone runner, optionally with sanitizer flags.
set -eu
cd "$(dirname "$0")/../../.."
mkdir -p build
state=$(mktemp -d "$PWD/build/podcast-cache.XXXXXX")
trap 'rm -rf "$state"' EXIT
${CC:-clang} -std=c11 -D_POSIX_C_SOURCE=200809L -DRF_HELM_MEDIA \
  -Wall -Wextra -Wpedantic -Werror -g ${PODCAST_TEST_CFLAGS:-} \
  -Isource/native -Isource/shared $(pkg-config --cflags sdl2 sqlite3 libcjson) \
  source/tests/media_worker/podcast_cache_test.c source/native/media_worker.c \
  source/native/media_wire.c source/native/media_catalog.c source/native/media_device.c \
  source/native/media_storage.c source/native/noc_media.c source/native/noc_assets.c source/shared/media_store.c source/shared/store.c \
  -Wl,--wrap=gettimeofday,--wrap=rf_podcast_wifi,--wrap=rf_podcast_available,--wrap=rf_podcast_persist $(pkg-config --libs sdl2 sqlite3 libcjson) -pthread -lm -o "$state/test"
XDG_STATE_HOME="$state" "$state/test" "$state"
