CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Iinclude
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -Werror
LDLIBS += -lncursesw

SOURCES := $(wildcard src/*.c)
HEADERS := $(wildcard include/*.h)
TARGET := build/clementine

.PHONY: all clean test debug sanitize

all: $(TARGET)

$(TARGET): $(SOURCES) $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(SOURCES) -o $@ $(LDLIBS)

test: $(TARGET)
	python3 tests/smoke_test.py

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) -g -O0" all

sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer" all

clean:
	rm -rf build
