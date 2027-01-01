CC = clang
PKG_CONFIG ?= pkg-config
FFMPEG ?= ffmpeg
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
HELM_DATE_DEPS = source/deps/c-dt
HELM_DATE_CORE = $(addprefix $(HELM_DATE_DEPS)/,dt_core.c dt_util.c)
GUI = $(DOCUMENT) $(HELM_DATE_CORE) source/shared/main.c source/shared/ui.c source/shared/theme.c source/shared/text_pango.c \
  source/shared/viewport.c source/shared/store.c source/shared/listview.c \
  source/shared/session_model.c
HEADERS = $(wildcard source/shared/*.h source/deps/md4c/*.h $(HELM_DATE_DEPS)/*.h) source/shared/grapheme_data.inc
GFX = build/SDL2_gfxPrimitives.o build/SDL2_rotozoom.o
CPPFLAGS += -isystem source/deps/SDL2_gfx
NOC_SYNC_CORE = source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c $(HELM_DATE_CORE)
NOC_CORE = source/native/noc_transport.c $(NOC_SYNC_CORE)
NOC_HEADERS = $(wildcard source/native/*.h source/native/*.inc)
NOC_FLAGS = -Isource/native $(shell $(PKG_CONFIG) --cflags libcurl libcjson)
NOC_LIBS = $(shell $(PKG_CONFIG) --libs libcurl libcjson)

MEDIA_LANE = $(addprefix source/native/media_,worker.c wire.c catalog.c device.c)
MEDIA_STORE = source/shared/media_store.c source/shared/store.c source/native/noc_assets.c
MEDIA_SESSION = source/shared/media_session.c
MEDIA_DISK = source/native/media_storage.c
MEDIA_HOST = $(MEDIA_DISK) source/native/media_host.c
MEDIA_UI = source/tests/media_ui
MEDIA_TEST = source/tests/media_worker
MEDIA_BINS = $(addprefix build/media-,session-test native-test store-test wire-test catalog-test http-test lane-test view-test flow-test parity-test)
MEDIA_FLAGS = -DRF_NOC_CLIENT -DRF_HELM_MEDIA
PODCAST_BINS = $(addprefix build/podcast-,player-test cache-test platform-test)

.PHONY: all test test-media analyze demo bench clean
all: build/refainery-preview

STB_IMAGES = source/deps/stb/stb_image.h source/deps/stb/stb_image_write.h
build/noc-media-test build/noc-sync-test build/noc-worker-test: $(STB_IMAGES)

$(STB_IMAGES) source/deps/stb/stb_truetype.h:
	@test -f "$@" || { echo 'Missing stb: run git submodule update --init --recursive' >&2; exit 1; }

build:
	mkdir -p $@

$(GFX): build/%.o: source/deps/SDL2_gfx/%.c $(wildcard source/deps/SDL2_gfx/*.h) | build
	$(CC) -O2 $(SDL_FLAGS) -c $< -o $@

build/refainery-preview build/render-loop-test build/helm-benchmark: $(GFX) source/deps/stb/stb_truetype.h
build/LICENSE-c-dt.txt: $(HELM_DATE_DEPS)/LICENCE | build
	cp $< $@

build/refainery-preview: $(GUI) $(HEADERS) | build/LICENSE-c-dt.txt
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(GUI) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

build/store-test: source/tests/store_test.c source/shared/store.c $(HEADERS) | build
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

build/noc-media-test: source/tests/noc_media_test.c source/native/noc_media.c source/shared/file_handoff.h $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native source/tests/noc_media_test.c source/native/noc_media.c $(LDFLAGS) -lm -o $@

build/render-loop-test: source/tests/render_loop_test.c source/tests/reader_benchmark.h \
  source/tests/reader_layout_test.h source/tests/reader_modal_test.h source/tests/task_marker_test.h \
  source/tests/floor_load_test.h source/tests/floor_churn_test.h source/tests/floor_anchor_test.h \
  source/tests/bench_floor_fixture.h source/tests/mess_load_test.h source/tests/keyboard_motion_test.h $(GUI) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -Wl,--wrap=md_parse -lm -o $@

build/screen-rows-test: source/tests/screen_rows_test.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DB_FLAGS) $< $(LDFLAGS) -o $@

build/noc-worker-test: source/tests/noc_worker_test.c source/native/noc_worker.c \
  $(NOC_CORE) source/native/noc_platform.c source/native/noc_media.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(SDL_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) $(SDL_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -lm -o $@

build/assets-test: source/tests/assets_test.c source/native/noc_assets.c source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(DB_LIBS) -o $@

build/bunk-art-test: source/tests/bunk_art_test.c $(GUI) $(HEADERS) $(GFX) source/deps/stb/stb_truetype.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

test: test-floor-operator
.PHONY: test-floor-operator
test-floor-operator: build/floor-operator-test
	$<

build/floor-operator-test: source/tests/floor_operator_test.c $(NOC_SYNC_CORE) source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/backfill-test: source/tests/backfill_test.c source/tests/image_send_test.h $(NOC_SYNC_CORE) source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/rec-test: source/tests/rec_test.c $(NOC_SYNC_CORE) source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/rec-writes-test: source/tests/rec_writes_test.c $(NOC_SYNC_CORE) source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -pthread -lm -o $@

build/rec-view-test: source/tests/rec_view_test.c source/tests/chat_motion_test.h source/tests/mess_menu_test.h source/tests/rec_async_test.h source/tests/startup_cache_test.h \
  source/tests/rec_original_test.h source/tests/bench_list_viewport.h source/tests/rec_news_scope_test.h \
  $(GUI) $(HEADERS) $(NOC_HEADERS) $(NOC_CORE) \
  $(MEDIA_LANE) $(MEDIA_STORE) $(MEDIA_SESSION) $(MEDIA_HOST) source/native/noc_worker.c \
  source/native/noc_platform.c source/native/noc_media.c $(STB_IMAGES) $(GFX) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) \
	  $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -Wl,--wrap=rf_text_measure,--wrap=rf_text_bake -pthread -lm -o $@

build/media-session-test: source/tests/media_session_test.c $(MEDIA_SESSION) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

build/media-native-test: source/tests/media_native_test.c $(MEDIA_HOST) $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native $(filter %.c,$^) $(LDFLAGS) -pthread -o $@

build/media-store-test: source/tests/media_store/media_store_test.c \
  source/tests/media_store/media_open_bench.h $(MEDIA_STORE) source/native/noc_assets.h \
  source/native/noc_media.h source/native/noc_thumbnails.inc $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(DB_LIBS) -o $@

build/media-view-test: $(MEDIA_UI)/media_view_test.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) -o $@

build/media-http-test: $(MEDIA_TEST)/media_http_test.c source/native/noc_transport.c $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) -o $@

build/media-wire-test build/media-catalog-test: source/native/media_wire.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) -ffunction-sections $(filter %.c,$^) $(LDFLAGS) -Wl,--gc-sections $(NOC_LIBS) -o $@

build/media-wire-test: $(MEDIA_TEST)/media_worker_test.c
build/media-catalog-test: $(MEDIA_TEST)/media_catalog_test.c source/native/media_catalog.c

build/media-roaming-test build/podcast-roaming-test: CPPFLAGS += -DRF_UNRESTRICTED_DOWNLOADS
build/media-roaming-test build/media-lane-test: CPPFLAGS += $(MEDIA_FLAGS)
build/media-roaming-test build/media-lane-test: $(MEDIA_TEST)/media_lane_test.c $(MEDIA_LANE) $(MEDIA_STORE) $(MEDIA_DISK) \
  source/native/noc_media.c $(STB_IMAGES) $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) \
	  -Wl,--wrap=rf_media_disk_stat,--wrap=rf_media_disk_discard $(NOC_LIBS) $(SDL_LIBS) $(DB_LIBS) -pthread -lm -o $@

build/text-ios-pixels-test: source/iOS/tests/text_pixels_test.c source/shared/text.h source/iOS/text_pixels.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $< $(LDFLAGS) $(SDL_LIBS) -o $@

build/media-ios-sample-test: source/iOS/tests/playback_sample_test.c source/iOS/media_sample.h source/iOS/media_audio_lifetime.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/iOS $< $(LDFLAGS) -lm -o $@

MEDIA_APP = $(GUI) $(NOC_CORE) $(MEDIA_LANE) $(MEDIA_STORE) $(MEDIA_SESSION) $(MEDIA_HOST) \
  source/native/noc_worker.c source/native/noc_platform.c source/native/noc_media.c \
  $(STB_IMAGES) $(GFX) $(HEADERS) $(NOC_HEADERS)

build/media-flow-test: $(MEDIA_UI)/media_flow_test.c $(MEDIA_APP) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -pthread -lm -o $@

build/media-parity-test: $(MEDIA_UI)/media_parity_test.c $(MEDIA_SESSION) $(MEDIA_HOST) $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native $(filter %.c,$^) $(LDFLAGS) -pthread -o $@

build/podcast-player-test: $(MEDIA_UI)/podcast_player_test.c $(NOC_SYNC_CORE) \
  source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) -ffunction-sections $(filter %.c,$^) $(LDFLAGS) -Wl,--gc-sections $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/podcast-roaming-test build/podcast-cache-test: $(MEDIA_TEST)/podcast_cache_test.c $(MEDIA_LANE) $(MEDIA_STORE) $(MEDIA_DISK) \
  source/native/noc_media.c $(STB_IMAGES) $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) \
	  -Wl,--wrap=gettimeofday,--wrap=rf_podcast_wifi,--wrap=rf_podcast_available,--wrap=rf_podcast_persist \
	  $(NOC_LIBS) $(SDL_LIBS) $(DB_LIBS) -pthread -lm -o $@

build/podcast-platform-test: source/tests/podcast_platform_test.c $(MEDIA_DISK) $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isource/native $(filter %.c,$^) $(LDFLAGS) -pthread -o $@

build/media-fixture.wav: Makefile | build
	$(FFMPEG) -nostdin -v error -y -f lavfi -i anullsrc=r=8000:cl=mono -t 0.5 -c:a pcm_s16le $@

build/media-fixture.mp4: Makefile | build
	$(FFMPEG) -nostdin -v error -y -f lavfi -i testsrc2=s=32x32:r=8 \
	  -f lavfi -i anullsrc=r=44100:cl=mono -t 0.5 -c:v libx264 -profile:v baseline -c:a aac $@

test-media: $(MEDIA_BINS) $(PODCAST_BINS) build/podcast-roaming-test build/media-roaming-test build/photo-refresh-test build/media-ios-sample-test build/media-fixture.wav build/media-fixture.mp4
	build/media-ios-sample-test
	@set -eu; for case in stalled-sync adjacent opening open dismiss held-done loading closed coalesced foreground released evicted backfill-denied backfill-pending; do \
	  SDL_VIDEODRIVER=dummy build/photo-refresh-test "$$case"; done
	python3 $(MEDIA_TEST)/media_http_fixture.py "$(CURDIR)/build/media-http-test"
	@set -eu; for name in session store wire catalog view; do build/media-$$name-test; done
	@set -eu; state=$$(mktemp -d); trap 'rm -rf "$$state"' EXIT; \
	  XDG_STATE_HOME="$$state/native" build/media-native-test; \
	  XDG_STATE_HOME="$$state/lane" build/media-lane-test "$$state/cache.sqlite" "$$state/replacement.sqlite"; \
	  XDG_STATE_HOME="$$state/roaming" RF_MEDIA_LANE_CASE=ranges build/media-roaming-test "$$state/roaming.sqlite" "$$state/unused.sqlite"; \
	  XDG_STATE_HOME="$$state/parity" build/media-parity-test; \
	  XDG_STATE_HOME="$$state/flow" SDL_VIDEODRIVER=dummy RF_MEDIA_TEST_STORAGE=1 build/media-flow-test build/media-fixture.wav build/media-fixture.mp4; \
	  XDG_STATE_HOME="$$state/podcast-cache" build/podcast-cache-test "$$state"; \
	  for mode in cellular unknown; do mkdir "$$state/$$mode"; \
	    XDG_STATE_HOME="$$state/$$mode" build/podcast-roaming-test "$$state/$$mode" "$$mode"; done; \
	  XDG_STATE_HOME="$$state/podcast-platform" build/podcast-platform-test; \
	  (cd "$$state" && "$(CURDIR)/build/podcast-player-test")

build/document-test: source/tests/document_test.c $(DOCUMENT) source/shared/text_pango.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(NOC_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(NOC_LIBS) -o $@

build/document-store-test: source/tests/test_document_store.c $(NOC_SYNC_CORE) source/shared/store.c $(HEADERS) $(NOC_HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(filter %.c,$^) $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) -lm -o $@

build/bench-state-test: source/tests/bench_state_test.c source/tests/bench_state.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) -o $@

test: all test-media build/bench-photo-test build/bench-state-test build/text-ios-pixels-test build/bunk-art-test build/document-test build/document-store-test build/rec-test build/rec-writes-test build/rec-view-test build/assets-test build/backfill-test build/screen-rows-test build/render-loop-test build/store-test build/session-model-test build/viewport-test build/listview-test build/noc-probe build/noc-sync-test build/parts-test build/noc-media-test build/noc-worker-test
	node --test source/tests/branding.test.mjs source/tests/noc_browser_test.mjs \
	  source/tests/web_media.test.mjs source/tests/web_podcast.test.mjs
	build/text-ios-pixels-test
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
	build/bench-state-test
	SDL_VIDEODRIVER=dummy build/bench-photo-test
	python3 -B source/tests/test_kuromame_runner.py
	python3 -B source/tests/test_floor_replay.py
	python3 -B source/tests/test_rec_benchmark.py
	python3 -B source/tests/test_compare_kuromame.py
	SDL_VIDEODRIVER=dummy build/bunk-art-test
	build/noc-worker-test
	build/backfill-test
	build/rec-test
	build/rec-writes-test
	SDL_VIDEODRIVER=dummy build/rec-view-test
	build/assets-test
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot build/preview-home.bmp
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot-chat build/preview-chat.bmp

demo: all
	build/refainery-preview

build/helm-benchmark: $(GUI) $(HEADERS) | build/LICENSE-c-dt.txt
	$(CC) $(CPPFLAGS) -DRF_BENCHMARK $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(GUI) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -lm -o $@

build/bench-photo-test: $(MEDIA_UI)/bench_photo_test.c source/tests/bench_photo.h $(MEDIA_APP) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) \
	  $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -pthread -lm -o $@

build/photo-refresh-test: $(MEDIA_UI)/photo_refresh_test.c $(MEDIA_APP) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter-out source/shared/main.c source/native/noc_worker.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) \
	  $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) \
	  -Wl,--wrap=rf_noc_request -pthread -lm -o $@

build/rec-benchmark-extras: REC_BENCH_FLAGS := -DRF_BENCH_EXTRAS
build/rec-benchmark-extras-player: REC_BENCH_FLAGS := -DRF_BENCH_EXTRAS -DRF_BENCH_PLAYERS -Ibuild/helmbench-player
build/rec-benchmark-deep: REC_BENCH_FLAGS := -DRF_BENCH_DEEP
build/rec-benchmark-large: REC_BENCH_FLAGS := -DRF_BENCH_DEEP -DRF_BENCH_LARGE
build/rec-benchmark-prepared: REC_BENCH_FLAGS := -DRF_BENCH_DEEP -DRF_BENCH_LARGE -DRF_BENCH_ARTWORK -DRF_BENCH_HEAVY -DRF_BENCH_PREPARED
build/rec-benchmark-heavy: REC_BENCH_FLAGS := -DRF_BENCH_DEEP -DRF_BENCH_LARGE -DRF_BENCH_ARTWORK -DRF_BENCH_HEAVY
build/rec-benchmark-artwork: REC_BENCH_FLAGS := -DRF_BENCH_DEEP -DRF_BENCH_LARGE -DRF_BENCH_ARTWORK
build/rec-benchmark-replay: REC_BENCH_FLAGS := -DRF_BENCH_DEEP -DRF_BENCH_REPLAY
build/rec-benchmark-replay: build/floor-replay.inc
build/rec-benchmark build/rec-benchmark-deep build/rec-benchmark-large build/rec-benchmark-artwork build/rec-benchmark-heavy build/rec-benchmark-prepared build/rec-benchmark-replay build/rec-benchmark-extras build/rec-benchmark-extras-player: source/tests/rec_benchmark.h $(wildcard source/tests/bench_*.h) $(MEDIA_APP) | build/LICENSE-c-dt.txt
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) -DRF_REC_BENCHMARK $(REC_BENCH_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter %.c,$^) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -pthread -lm -o $@

build/helmbench-player/fixtures.h: scripts/prepare_bench_players.py
	python3 -B $< "$(FFMPEG)"

build/rec-benchmark-extras-player: build/helmbench-player/fixtures.h

REC_BENCH_EXTRAS := $(if $(filter 1,$(HELM_BENCH_PLAYERS)),extras-player,extras)
REC_BENCH_VARIANTS := $(if $(filter 1,$(HELM_BENCH_PREPARED)),prepared) $(if $(filter 1,$(HELM_BENCH_HEAVY)),heavy) $(if $(filter 1,$(HELM_BENCH_ARTWORK)),artwork) $(if $(filter 1,$(HELM_BENCH_LARGE)),large) $(if $(filter 1,$(HELM_BENCH_REPLAY)),replay) $(if $(filter 1,$(HELM_BENCH_DEEP)),deep) $(if $(filter 1,$(HELM_BENCH_EXTRAS)),$(REC_BENCH_EXTRAS))
REC_BENCH_VARIANT := $(or $(strip $(REC_BENCH_VARIANTS)),standard)
REC_BENCH_SUFFIX := $(addprefix -,$(filter-out standard,$(REC_BENCH_VARIANT)))
REC_BENCH_LOG := build/rec-bench$(REC_BENCH_SUFFIX).log
.PHONY: bench-rec
bench-rec: $(if $(word 2,$(REC_BENCH_VARIANTS)),$(error Select only one HELMbench variant))
bench-rec: $(if $(and $(filter 1,$(HELM_BENCH_PLAYERS)),$(filter-out extras-player,$(REC_BENCH_VARIANT))),$(error HELM_BENCH_PLAYERS requires HELM_BENCH_EXTRAS=1))
bench-rec: build/rec-benchmark$(REC_BENCH_SUFFIX)
	@set -e; state=$$(mktemp -d "$(CURDIR)/build/bench-state.XXXXXX"); trap 'rm -rf "$$state"' EXIT; \
	  HELM_BENCH_STATE="$$state" SDL_VIDEODRIVER=dummy $< >$(REC_BENCH_LOG) 2>&1 || \
	  { grep '^perf: error ' $(REC_BENCH_LOG) >&2 || :; exit 1; }
	python3 -B scripts/rec_benchmark.py --expect-variant $(REC_BENCH_VARIANT) --expect-current $(REC_BENCH_LOG)

bench: build/helm-benchmark
	SDL_VIDEODRIVER=dummy build/helm-benchmark >build/bench.log 2>&1
	python3 scripts/summarize_benchmark.py build/bench.log

analyze: | build
	@set -e; for source in $(sort $(filter-out $(MD4C),$(GUI)) $(NOC_CORE) source/native/noc_worker.c source/native/noc_platform.c $(wildcard source/tests/*.c)); do \
		$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(NOC_FLAGS) "$${source}" -o "build/$$(basename "$${source}" .c).plist"; \
	done
	@set -e; for source in source/shared/main.c source/native/noc_worker.c source/tests/rec_view_test.c $(MEDIA_LANE) \
	  $(MEDIA_SESSION) source/shared/media_store.c $(MEDIA_HOST) $(wildcard source/tests/media_*/*.c); do \
		$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(NOC_FLAGS) "$${source}" -o "build/media-$$(basename "$${source}" .c).plist"; \
	done
	$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) -Isource/iOS \
	  source/iOS/tests/playback_sample_test.c -o build/media-ios-sample.plist
	$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) \
	  source/iOS/tests/text_pixels_test.c -o build/text-ios-pixels.plist

clean:
	rm -rf build

# Isolated civil-date vectors; no SDL, database or network libraries.

.PHONY: test-date
build/helm-date-test: source/tests/helm_date_test.c source/shared/helm_date.h $(HELM_DATE_CORE) \
  $(wildcard $(HELM_DATE_DEPS)/*.h) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

test-date: build/helm-date-test
	@set -eu; for zone in UTC0 Asia/Tokyo America/New_York Europe/Berlin Pacific/Apia; do \
	  printf '%s: ' "$$zone"; TZ="$$zone" $<; \
	done

test: test-date test-bunk-view test-bunk-sync

.PHONY: test-bunk-sync
test-bunk-sync: | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) $(SDL_FLAGS) source/tests/bunk_sync_test.c \
	  source/native/noc_sync.c source/native/noc_outbox.c source/native/noc_assets.c \
	  source/native/noc_worker.c source/native/noc_media.c source/shared/store.c $(HELM_DATE_CORE) \
	  $(LDFLAGS) $(NOC_LIBS) $(DB_LIBS) $(SDL_LIBS) -lm -o build/bunk-sync-test
	TZ=Asia/Tokyo build/bunk-sync-test

build/bunk-view-test: source/tests/bunk_view_test.c $(GUI) $(HEADERS) $(NOC_HEADERS) $(NOC_CORE) \
  $(MEDIA_LANE) $(MEDIA_STORE) $(MEDIA_SESSION) $(MEDIA_HOST) source/native/noc_worker.c \
  source/native/noc_platform.c source/native/noc_media.c $(STB_IMAGES) $(GFX) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MEDIA_FLAGS) $(NOC_FLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) \
	  $(filter-out source/shared/main.c,$(filter %.c,$^)) $(GFX) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) \
	  $(DB_LIBS) $(NOC_LIBS) $(shell $(PKG_CONFIG) --libs libcrypto) -pthread -lm -o $@

.PHONY: test-bunk-view
test-bunk-view: build/bunk-view-test
	SDL_VIDEODRIVER=dummy $<

.PHONY: test-bunk-e2e
test-bunk-e2e: | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NOC_FLAGS) $(DB_FLAGS) source/tests/bunk_e2e.c \
	  $(NOC_CORE) source/native/noc_media.c source/shared/store.c $(LDFLAGS) \
	  $(NOC_LIBS) $(DB_LIBS) -lm -o build/bunk-e2e
	node --test scripts/test-bunk-e2e.mjs
