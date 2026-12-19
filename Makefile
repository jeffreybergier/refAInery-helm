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
GUI = source/shared/main.c source/shared/theme.c source/shared/text_pango.c \
  source/shared/viewport.c source/shared/worker.c source/shared/store.c
HEADERS = $(wildcard source/shared/*.h)

.PHONY: all test analyze demo clean
all: build/refainery-preview

build:
	mkdir -p $@

build/refainery-preview: $(GUI) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) $(GUI) $(LDFLAGS) $(SDL_LIBS) $(TEXT_LIBS) $(DB_LIBS) -o $@

build/store-test: source/tests/store_test.c source/shared/store.c source/shared/store.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DB_FLAGS) source/tests/store_test.c source/shared/store.c $(LDFLAGS) $(DB_LIBS) -o $@

build/viewport-test: source/tests/viewport_test.c source/shared/viewport.c source/shared/viewport.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) source/tests/viewport_test.c source/shared/viewport.c $(LDFLAGS) -o $@

build/worker-test: source/tests/worker_test.c source/shared/worker.c source/shared/store.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(DB_FLAGS) source/tests/worker_test.c source/shared/worker.c source/shared/store.c $(LDFLAGS) $(SDL_LIBS) $(DB_LIBS) -o $@

test: all build/store-test build/viewport-test build/worker-test
	build/store-test
	build/viewport-test
	build/worker-test
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot build/preview-home.bmp
	SDL_VIDEODRIVER=dummy build/refainery-preview --snapshot-chat build/preview-chat.bmp

demo: all
	build/refainery-preview

analyze: | build
	@set -e; for source in $(GUI) $(wildcard source/tests/*.c); do \
		$(CC) --analyze -Xanalyzer -analyzer-werror $(CPPFLAGS) $(CFLAGS) $(SDL_FLAGS) $(TEXT_FLAGS) $(DB_FLAGS) "$${source}" -o "build/$$(basename "$${source}" .c).plist"; \
	done

clean:
	rm -rf build
