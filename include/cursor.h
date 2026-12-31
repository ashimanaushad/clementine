#ifndef CLEMENTINE_CURSOR_H
#define CLEMENTINE_CURSOR_H

#include <stddef.h>

typedef enum {
    CURSOR_OK = 0,
    CURSOR_ERR_ARGUMENT,
    CURSOR_ERR_RANGE
} CursorResult;
/* Move vertically by one line, clamping the byte column to the
 * target line length.
 * direction must be -1 (up) or 1 (down).
 * At the first or last line, the cursor remains unchanged.
 */
CursorResult cursor_move_vertical(
    const char *text,
    size_t length,
    size_t cursor,
    int direction,
    size_t *out_cursor
);

#endif
