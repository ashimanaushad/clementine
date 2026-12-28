
#include "cursor.h"

CursorResult cursor_move_vertical(
    const char *text,
    size_t length,
    size_t cursor,
    int direction,
    size_t *out_cursor)
{
    if (out_cursor == NULL || (text == NULL && length != 0)) {
        return CURSOR_ERR_ARGUMENT;
    }

    if (cursor > length || (direction != -1 && direction != 1)) {
        return CURSOR_ERR_RANGE;
    }

    *out_cursor = cursor;

    size_t current_start = cursor;

    while (current_start > 0 && text[current_start - 1] != '\n') {
        current_start--;
    }

    size_t current_column = cursor - current_start;
    size_t target_start;
    size_t target_end;

    if (direction < 0) {
        if (current_start == 0) {
            return CURSOR_OK;
        }

        target_end = current_start - 1;
        target_start = target_end;

        while (target_start > 0 && text[target_start - 1] != '\n') {
            target_start--;
        }
    } else {
        target_start = cursor;

        while (target_start < length && text[target_start] != '\n') {
            target_start++;
        }

        if (target_start == length) {
            return CURSOR_OK;
        }

        target_start++;
        target_end = target_start;

        while (target_end < length && text[target_end] != '\n') {
            target_end++;
        }
    }

    size_t target_length = target_end - target_start;
    size_t target_column = current_column;

    if (target_column > target_length) {
        target_column = target_length;
    }

    *out_cursor = target_start + target_column;

    return CURSOR_OK;
}
