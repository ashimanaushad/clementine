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

.PHONY: all clean test debug test-debug sanitize test-sanitize test-rope test-rope-debug test-rope-sanitize test-rope-default test-rope-default-sanitize test-pos test-pos-debug test-pos-sanitize

all: $(TARGET)

$(TARGET): $(SOURCES) $(ROPE_SOURCE) $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(SOURCES) $(ROPE_SOURCE) -o $@ $(LDLIBS)

test: $(TARGET)
	CLEMENTINE_BIN=$(abspath $(TARGET)) python3 tests/smoke_test.py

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
