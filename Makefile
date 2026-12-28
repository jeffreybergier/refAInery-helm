CC = clang
PKG_CONFIG ?= pkg-config
SDL_FLAGS := $(shell $(PKG_CONFIG) --cflags sdl2)
SDL_LIBS := $(shell $(PKG_CONFIG) --libs sdl2)
# pkg-config supplies third-party include paths; keep diagnostics on our code.
TEXT_FLAGS := $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags pangocairo))
TEXT_LIBS := $(shell $(PKG_CONFIG) --libs pangocairo)
DB_FLAGS := $(shell $(PKG_CONFIG) --cflags sqlite3)
DB_LIBS := $(shell $(PKG_CONFIG) --libs sqlite3)
WARNINGS = -Wall -Wextra -Wpedantic -Werror
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Isource/shared
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 $(WARNINGS)
MD4C = source/deps/md4c/md4c.c source/deps/md4c/entity.c
DOCUMENT = source/shared/markdown.c $(MD4C)
GUI = $(DOCUMENT) source/shared/main.c source/shared/ui.c source/shared/theme.c source/shared/text_pango.c \
  source/shared/viewport.c source/shared/store.c source/shared/listview.c \
  source/shared/session_model.c
HEADERS = $(wildcard source/shared/*.h source/deps/md4c/*.h) source/shared/grapheme_data.inc
GFX = build/SDL2_gfxPrimitives.o build/SDL2_rotozoom.o
CPPFLAGS += -isystem source/deps/SDL2_gfx
NOC_CORE = source/native/noc_transport.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c
NOC_HEADERS = $(wildcard source/native/*.h)
NOC_FLAGS = -Isource/native $(shell $(PKG_CONFIG) --cflags libcurl libcjson)
NOC_LIBS = $(shell $(PKG_CONFIG) --libs libcurl libcjson)

.PHONY: all test analyze demo bench clean
all: build/refainery-preview

build/noc-media-test build/noc-sync-test build/noc-worker-test: source/deps/stb/stb_image.h

source/deps/stb/stb_image.h source/deps/stb/stb_truetype.h:
	@test -f "$@" || { echo 'Missing stb: run git submodule update --init --recursive' >&2; exit 1; }

build:
	mkdir -p $@

$(GFX): build/%.o: source/deps/SDL2_gfx/%.c $(wildcard source/deps/SDL2_gfx/*.h) | build
	$(CC) -O2 $(SDL_FLAGS) -c $< -o $@

build/refainery-preview build/render-loop-test build/helm-benchmark: $(GFX) source/deps/stb/stb_truetype.h
build/refainery-preview: $(GUI) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(GUI) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

build/store-test: source/tests/store_test.c source/shared/store.c source/shared/store.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DB_FLAGS) source/tests/store_test.c source/shared/store.c $(LDFLAGS) $(DB_LIBS) -o $@

build/viewport-test: source/tests/viewport_test.c source/shared/viewport.c source/shared/viewport.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) source/tests/viewport_test.c source/shared/viewport.c $(LDFLAGS) -o $@

build/listview-test: source/tests/listview_test.c source/shared/listview.c source/shared/theme.c $(HEADERS) $(GFX) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) source/tests/listview_test.c source/shared/listview.c \
	  source/shared/theme.c source/shared/viewport.c $(GFX) $(LDFLAGS) $(SDL_LIBS) -lm -o $@

build/noc-probe: source/tests/noc_transport_test.c source/native/noc_transport.c $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) -o $@

build/session-model-test: source/tests/session_model_test.c source/shared/session_model.c \
  source/shared/session_model.h source/shared/store.h source/shared/store.c | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DB_FLAGS) source/tests/session_model_test.c \
	  source/shared/session_model.c source/shared/store.c $(LDFLAGS) $(DB_LIBS) -o $@

build/noc-sync-test: source/tests/noc_sync_test.c $(NOC_CORE) source/native/noc_media.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/parts-test: source/tests/parts_test.c source/shared/parts.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) source/tests/parts_test.c $(LDFLAGS) -o $@

build/noc-media-test: source/tests/noc_media_test.c source/native/noc_media.c $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native source/tests/noc_media_test.c source/native/noc_media.c $(LDFLAGS) -lm -o $@

build/render-loop-test: source/tests/render_loop_test.c $(GUI) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

build/screen-rows-test: source/tests/screen_rows_test.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DB_FLAGS) $< $(LDFLAGS) -o $@

build/noc-worker-test: source/tests/noc_worker_test.c source/native/noc_worker.c \
  $(NOC_CORE) source/native/noc_platform.c source/native/noc_media.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(SDL_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) $(SDL_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -lm -o $@

build/assets-test: source/tests/assets_test.c source/native/noc_assets.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(DB_LIBS) -o $@

build/backfill-test: source/tests/backfill_test.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/rec-test: source/tests/rec_test.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/rec-view-test: source/tests/rec_view_test.c $(GUI) $(HEADERS) $(NOC_HEADERS) $(NOC_CORE) source/native/noc_worker.c source/native/noc_platform.c source/native/noc_media.c $(GFX) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -DRF_NOC_CLIENT $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -lm -o $@

build/document-test: source/tests/document_test.c $(DOCUMENT) source/shared/text_pango.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(NOC_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(NOC_LIBS) -o $@

build/document-store-test: source/tests/test_document_store.c source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

test: all build/document-test build/document-store-test build/rec-test build/rec-view-test build/assets-test build/backfill-test build/screen-rows-test build/render-loop-test build/store-test build/session-model-test build/viewport-test build/listview-test build/noc-probe build/noc-sync-test build/parts-test build/noc-media-test build/noc-worker-test
	node --test source/tests/branding.test.mjs
	build/document-test
	build/document-store-test
	build/noc-probe
	build/store-test
	build/session-model-test
	build/viewport-test
	build/listview-test
	build/screen-rows-test
	build/parts-test
	build/noc-media-test
	SDL_VIDEODRIVER=dummy build/render-loop-test
	build/noc-worker-test
	build/backfill-test
	build/rec-test
	SDL_VIDEODRIVER=dummy build/rec-view-test
	build/assets-test
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot build/preview-home.bmp
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot-chat build/preview-chat.bmp

demo: all
	build/refainery-preview

build/helm-benchmark: $(GUI) $(HEADERS) | build
	$(CC) $(CPPFLAGS) -DRF_BENCHMARK $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(GUI) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

bench: build/helm-benchmark
	SDL_VIDEODRIVER=dummy build/helm-benchmark >build/bench.log 2>&1
	python3 scripts/summarize_benchmark.py build/bench.log

analyze: | build
	@set -e; for source in $(filter-out $(MD4C),$(GUI)) $(NOC_CORE) source/native/noc_worker.c source/native/noc_platform.c $(wildcard source/tests/*.c); do \
		$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(NOC_FLAGS) "$${source}" -o "build/$$(basename "$${source}" .c).plist"; \
	done

clean:
	rm -rf build
