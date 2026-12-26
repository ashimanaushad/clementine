#ifndef CLEMENTINE_TEXT_POSITION_H
#define CLEMENTINE_TEXT_POSITION_H

#include <stddef.h>

typedef enum {
    TEXT_POSITION_OK = 0,
    TEXT_POSITION_ERR_ARGUMENT,
    TEXT_POSITION_ERR_RANGE,
    TEXT_POSITION_ERR_UTF8
} TextPositionResult;

/* Embedded NUL is rejected. Columns count bytes; interior code-point offsets fail. */
TextPositionResult text_position_from_offset_bytes(
    const char *text, size_t length, size_t offset,
    size_t *out_line, size_t *out_byte_column);

/* Columns count scalar values; embedded NUL and interior offsets are errors. */
TextPositionResult text_position_from_offset_codepoints(
    const char *text, size_t length, size_t offset,
    size_t *out_line, size_t *out_codepoint_column);

#endif
