#include "text_position.h"

#include <stdint.h>

static size_t sequence_width(unsigned char lead)
{
    if (lead < 0x80) return 1;
    if (lead >= 0xc2 && lead <= 0xdf) return 2;
    if (lead >= 0xe0 && lead <= 0xef) return 3;
    if (lead >= 0xf0 && lead <= 0xf4) return 4;
    return 0;
}

static int decode(const unsigned char *text, size_t length, size_t index,
                  size_t *width)
{
    unsigned char lead = text[index];
    size_t count = sequence_width(lead);
    if (count == 0 || count > length - index) return 0;
    if (count > 1 && (text[index + 1] < 0x80 || text[index + 1] > 0xbf)) return 0;
    if (count > 2 && (text[index + 2] < 0x80 || text[index + 2] > 0xbf)) return 0;
    if (count > 3 && (text[index + 3] < 0x80 || text[index + 3] > 0xbf)) return 0;
    if ((lead == 0xe0 && text[index + 1] < 0xa0) ||
        (lead == 0xed && text[index + 1] >= 0xa0) ||
        (lead == 0xf0 && text[index + 1] < 0x90) ||
        (lead == 0xf4 && text[index + 1] >= 0x90)) return 0;
    *width = count;
    return 1;
}

static TextPositionResult position(const char *text, size_t length,
                                   size_t offset, size_t *out_line,
                                   size_t *out_column, int codepoints)
{
    if (out_line != NULL) *out_line = 0;
    if (out_column != NULL) *out_column = 0;
    if (out_line == NULL || out_column == NULL || (text == NULL && length != 0))
        return TEXT_POSITION_ERR_ARGUMENT;
    if (offset > length) return TEXT_POSITION_ERR_RANGE;

    const unsigned char *bytes = (const unsigned char *)text;
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == 0) return TEXT_POSITION_ERR_UTF8;
    }
    size_t index = 0;
    size_t line = 0, column = 0;
    while (index < offset) {
        size_t width;
        if (bytes[index] == 0 || !decode(bytes, offset, index, &width))
            return TEXT_POSITION_ERR_UTF8;
        if (width > offset - index) return TEXT_POSITION_ERR_UTF8;
        if (width == 1 && bytes[index] == '\n') {
            line++;
            column = 0;
        } else {
            column += codepoints ? 1 : width;
        }
        index += width;
    }
    *out_line = line;
    *out_column = column;
    return TEXT_POSITION_OK;
}

TextPositionResult text_position_from_offset_bytes(
    const char *text, size_t length, size_t offset,
    size_t *out_line, size_t *out_byte_column)
{
    return position(text, length, offset, out_line, out_byte_column, 0);
}

TextPositionResult text_position_from_offset_codepoints(
    const char *text, size_t length, size_t offset,
    size_t *out_line, size_t *out_codepoint_column)
{
    return position(text, length, offset, out_line, out_codepoint_column, 1);
}
