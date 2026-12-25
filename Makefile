
CC = gcc

CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -Iinclude
NCURSES_CFLAGS = $(shell pkg-config --cflags ncursesw)
NCURSES_LIBS = $(shell pkg-config --libs ncursesw)

SRC = $(wildcard src/*.c)
TARGET = build/clementine

.PHONY: all clean test debug sanitize

all: $(TARGET)

$(TARGET): $(SRC)
	mkdir -p build
	$(CC) $(CFLAGS) $(NCURSES_CFLAGS) $(SRC) -o $(TARGET) $(NCURSES_LIBS)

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
