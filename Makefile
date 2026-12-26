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

.PHONY: all clean test debug test-debug sanitize test-sanitize test-rope test-rope-debug test-rope-sanitize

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
