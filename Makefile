CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Iinclude
CFLAGS ?=
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror
LDLIBS += -lncursesw

SOURCES := $(wildcard src/*.c)
ROPE_SOURCE := src/rope/rope.c
HEADERS := $(wildcard include/*.h)
BUILD_DIR ?= build
TARGET := $(BUILD_DIR)/clementine
DEBUG_TARGET := $(BUILD_DIR)/debug/clementine
SANITIZE_TARGET := $(BUILD_DIR)/sanitize/clementine
.PHONY: all clean test debug test-debug sanitize test-sanitize test-rope test-rope-debug test-rope-sanitize test-rope-default test-rope-default-sanitize test-pos test-pos-debug test-pos-sanitize test-engine test-engine-debug test-engine-sanitize test-keymap test-keymap-debug test-keymap-sanitize test-cursor test-cursor-debug test-cursor-sanitize
all: $(TARGET)

$(TARGET): $(SOURCES) $(ROPE_SOURCE) $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(SOURCES) $(ROPE_SOURCE) -o $@ $(LDLIBS)

test: $(TARGET)
	CLEMENTINE_BIN=$(abspath $(TARGET)) python3 tests/smoke_test.py

.PHONY: test-ui
test-ui: $(TARGET)
	CLEMENTINE_BIN=$(abspath $(TARGET)) python3 tests/test_ui.py

debug: $(DEBUG_TARGET)

$(DEBUG_TARGET): $(SOURCES) $(ROPE_SOURCE) $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O0 $(LDFLAGS) $(SOURCES) $(ROPE_SOURCE) -o $@ $(LDLIBS)

test-debug: $(DEBUG_TARGET)
	CLEMENTINE_BIN=$(abspath $(DEBUG_TARGET)) python3 tests/smoke_test.py

sanitize: $(SANITIZE_TARGET)

$(SANITIZE_TARGET): $(SOURCES) $(ROPE_SOURCE) $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined \
		-fno-omit-frame-pointer $(LDFLAGS) $(SOURCES) $(ROPE_SOURCE) -o $@ $(LDLIBS)

test-sanitize: $(SANITIZE_TARGET)
	ASAN_OPTIONS=detect_leaks=1 CLEMENTINE_BIN=$(abspath $(SANITIZE_TARGET)) \
		python3 tests/smoke_test.py

clean:
	rm -rf $(BUILD_DIR)

ROPE_TEST := build/test-rope
ROPE_CPPFLAGS := $(CPPFLAGS) -DCLEMENTINE_ROPE_TEST_HOOKS -DROPE_LEAF_MAX=8

test-rope: $(ROPE_TEST)
	./$(ROPE_TEST)

$(ROPE_TEST): src/rope/rope.c tests/test_rope.c include/rope.h
	mkdir -p $(@D)
	$(CC) $(ROPE_CPPFLAGS) $(CFLAGS) $(ROPE_SOURCE) tests/test_rope.c -o $@

test-rope-debug:
	mkdir -p build
	$(CC) $(ROPE_CPPFLAGS) $(CFLAGS) -g -O0 $(ROPE_SOURCE) tests/test_rope.c -o build/test-rope-debug
	./build/test-rope-debug

test-rope-sanitize:
	mkdir -p build
	$(CC) $(ROPE_CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(ROPE_SOURCE) tests/test_rope.c -o build/test-rope-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-rope-sanitize

test-rope-default:
	mkdir -p build
	$(CC) $(CPPFLAGS) -DCLEMENTINE_ROPE_TEST_HOOKS $(CFLAGS) $(ROPE_SOURCE) tests/test_rope.c -o build/test-rope-default
	./build/test-rope-default

test-rope-default-sanitize:
	mkdir -p build
	$(CC) $(CPPFLAGS) -DCLEMENTINE_ROPE_TEST_HOOKS $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(ROPE_SOURCE) tests/test_rope.c -o build/test-rope-default-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-rope-default-sanitize

POS_TEST := build/test-pos
POS_SOURCE := src/text_position.c
POS_HEADER := include/text_position.h

test-pos: $(POS_TEST)
	./$(POS_TEST)

$(POS_TEST): $(POS_SOURCE) tests/test_text_position.c $(POS_HEADER)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(POS_SOURCE) tests/test_text_position.c -o $@

test-pos-debug:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O0 $(POS_SOURCE) tests/test_text_position.c -o build/test-pos-debug
	./build/test-pos-debug

test-pos-sanitize:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(POS_SOURCE) tests/test_text_position.c -o build/test-pos-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-pos-sanitize

ENGINE_TEST := build/test-engine
ENGINE_SOURCES := src/engine.c src/rope/rope.c src/text_position.c
ENGINE_HEADERS := include/engine.h include/rope.h include/text_position.h
ENGINE_CPPFLAGS := $(CPPFLAGS) -DCLEMENTINE_ENGINE_TEST_HOOKS -DCLEMENTINE_ROPE_TEST_HOOKS

.PHONY: test-engine test-engine-debug test-engine-sanitize

test-engine: $(ENGINE_TEST)
	./$(ENGINE_TEST)

$(ENGINE_TEST): $(ENGINE_SOURCES) tests/test_engine.c $(ENGINE_HEADERS)
	mkdir -p $(@D)
	$(CC) $(ENGINE_CPPFLAGS) $(CFLAGS) $(ENGINE_SOURCES) tests/test_engine.c -o $@

test-engine-debug:
	mkdir -p build
	$(CC) $(ENGINE_CPPFLAGS) $(CFLAGS) -g -O0 $(ENGINE_SOURCES) tests/test_engine.c -o build/test-engine-debug
	./build/test-engine-debug

test-engine-sanitize:
	mkdir -p build
	$(CC) $(ENGINE_CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(ENGINE_SOURCES) tests/test_engine.c -o build/test-engine-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-engine-sanitize

KEYMAP_TEST := build/test-keymap
KEYMAP_SOURCE := src/keymap.c
KEYMAP_HEADER := include/keymap.h

test-keymap: $(KEYMAP_TEST)
	./$(KEYMAP_TEST)

$(KEYMAP_TEST): $(KEYMAP_SOURCE) tests/test_keymap.c $(KEYMAP_HEADER)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(KEYMAP_SOURCE) tests/test_keymap.c -o $@

test-keymap-debug:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O0 $(KEYMAP_SOURCE) tests/test_keymap.c -o build/test-keymap-debug
	./build/test-keymap-debug

test-keymap-sanitize:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(KEYMAP_SOURCE) tests/test_keymap.c -o build/test-keymap-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-keymap-sanitize
CURSOR_TEST := build/test-cursor
CURSOR_SOURCE := src/cursor.c
CURSOR_HEADER := include/cursor.h

test-cursor: $(CURSOR_TEST)
	./$(CURSOR_TEST)

$(CURSOR_TEST): $(CURSOR_SOURCE) tests/test_cursor.c $(CURSOR_HEADER)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CURSOR_SOURCE) tests/test_cursor.c -o $@

test-cursor-debug:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O0 $(CURSOR_SOURCE) tests/test_cursor.c -o build/test-cursor-debug
	./build/test-cursor-debug

test-cursor-sanitize:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(CURSOR_SOURCE) tests/test_cursor.c -o build/test-cursor-sanitize
	ASAN_OPTIONS=detect_leaks=1 ./build/test-cursor-sanitize
