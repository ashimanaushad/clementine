#include "cursor.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static void expect_move(const char *text, size_t length,
                        size_t cursor, int direction,
                        size_t expected)
{
    size_t result = SIZE_MAX;

    assert(cursor_move_vertical(text, length, cursor,
                                direction, &result) == CURSOR_OK);
        if (result != expected) {
    fprintf(stderr,
            "FAIL: cursor=%zu direction=%d expected=%zu actual=%zu\n",
            cursor, direction, expected, result);
    assert(result == expected);
}
}

int main(void)
{
    /* Empty document */
    expect_move("", 0, 0, -1, 0);
    expect_move("", 0, 0, 1, 0);

    /* First and last line boundaries */
    expect_move("abc\ndef", 7, 1, -1, 1);
    expect_move("abc\ndef", 7, 5, 1, 5);

    /* Vertical movement */
    expect_move("abc\ndef", 7, 1, 1, 5);
    expect_move("abc\ndef", 7, 5, -1, 1);

    /* Long line to short line: column clamping */
    expect_move("abcdef\nxy\nabcdef", 16, 5, 1, 9);
    expect_move("abcdef\nxy\nabcdef", 16, 9, 1, 12);

    /* Empty line navigation */
    expect_move("ab\n\ncd", 6, 1, 1, 3);
    expect_move("ab\n\ncd", 6, 3, 1, 4);
    expect_move("ab\n\ncd", 6, 3, -1,0);

    /* Trailing newline */
    expect_move("abc\n", 4, 3, 1, 4);
    expect_move("abc\n", 4, 4, -1, 0);

    /* Invalid arguments */
    size_t result = 99;

    assert(cursor_move_vertical(NULL, 1, 0, 1, &result) ==
           CURSOR_ERR_ARGUMENT);

    assert(cursor_move_vertical("abc", 3, 4, 1, &result) ==
           CURSOR_ERR_RANGE);

    assert(cursor_move_vertical("abc", 3, 1, 0, &result) ==
           CURSOR_ERR_RANGE);

    assert(cursor_move_vertical("abc", 3, 1, 1, NULL) ==
           CURSOR_ERR_ARGUMENT);

    puts("cursor tests passed");
    return 0;
}
