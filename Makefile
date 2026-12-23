
CC = gcc

CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -Iinclude
NCURSES_CFLAGS = $(shell pkg-config --cflags ncursesw)
NCURSES_LIBS = $(shell pkg-config --libs ncursesw)

SRC = $(wildcard src/*.c)
TARGET = build/clementine

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRC)
	mkdir -p build
	$(CC) $(CFLAGS) $(NCURSES_CFLAGS) $(SRC) -o $(TARGET) $(NCURSES_LIBS)

clean:
	rm -rf build
