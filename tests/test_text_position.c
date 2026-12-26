#include "text_position.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static void expect_bytes(const char *text, size_t length, size_t offset,
                         size_t expected_line, size_t expected_column)
{
    size_t line = SIZE_MAX, column = SIZE_MAX;
    assert(text_position_from_offset_bytes(text, length, offset,
                                           &line, &column) == TEXT_POSITION_OK);
    assert(line == expected_line && column == expected_column);
}

static void expect_codepoints(const char *text, size_t length, size_t offset,
                              size_t expected_line, size_t expected_column)
{
    size_t line = SIZE_MAX, column = SIZE_MAX;
    assert(text_position_from_offset_codepoints(text, length, offset,
                                                &line, &column) == TEXT_POSITION_OK);
    assert(line == expected_line && column == expected_column);
}

static void expect_utf8_error(const char *text, size_t length, size_t offset)
{
    size_t line = 9, column = 9;
    assert(text_position_from_offset_bytes(text, length, offset,
                                           &line, &column) == TEXT_POSITION_ERR_UTF8);
    assert(line == 0 && column == 0);
    line = column = 9;
    assert(text_position_from_offset_codepoints(text, length, offset,
                                                &line, &column) == TEXT_POSITION_ERR_UTF8);
    assert(line == 0 && column == 0);
}

int main(void)
{
    expect_bytes("", 0, 0, 0, 0);
    expect_bytes(NULL, 0, 0, 0, 0);
    expect_codepoints(NULL, 0, 0, 0, 0);
    expect_bytes("offset", 6, 0, 0, 0);
    expect_codepoints("offset", 6, 0, 0, 0);
    expect_bytes("ab\ncd", 5, 2, 0, 2);
    expect_bytes("ab\ncd", 5, 3, 1, 0);
    expect_bytes("\nab", 3, 1, 1, 0);
    expect_bytes("ab\n", 3, 3, 1, 0);
    expect_bytes("a\n\nb", 4, 3, 2, 0);
    expect_bytes("\n\n\n", 3, 3, 3, 0);
    expect_bytes("a\r\nb", 4, 1, 0, 1);
    expect_bytes("a\r\nb", 4, 2, 0, 2);
    expect_bytes("a\r\nb", 4, 3, 1, 0);
    expect_bytes("a\rb", 3, 2, 0, 2);

    const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
    expect_bytes(utf, sizeof(utf) - 1, 3, 0, 3);
    expect_codepoints(utf, sizeof(utf) - 1, 3, 0, 2);
    expect_codepoints(utf, sizeof(utf) - 1, 6, 0, 3);
    expect_codepoints(utf, sizeof(utf) - 1, 10, 0, 4);
    expect_bytes("e\xcc\x81", 3, 3, 0, 3);
    expect_codepoints("e\xcc\x81", 3, 3, 0, 2);
    expect_codepoints("\xe2\x82\xac\n\xf0\x9f\x98\x80", 8, 8, 1, 1);
    expect_codepoints("a\r\nb\n\xe2\x82\xac", 8, 3, 1, 0);
    expect_codepoints("a\r\nb\n\xe2\x82\xac", 8, 8, 2, 1);
    expect_utf8_error(utf, sizeof(utf) - 1, 2);

    const char *invalid[] = { "\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                              "\x80", "\xe2\x82" };
    const size_t invalid_lengths[] = { 2, 3, 4, 1, 2 };
    for (size_t i = 0; i < sizeof(invalid_lengths) / sizeof(invalid_lengths[0]); i++)
        expect_utf8_error(invalid[i], invalid_lengths[i], invalid_lengths[i]);
    expect_utf8_error("\xe2\x82", 2, 1);
    const char embedded_nul[] = { 'a', '\0', 'b' };
    expect_utf8_error(embedded_nul, sizeof(embedded_nul), 2);
    expect_utf8_error(embedded_nul, sizeof(embedded_nul), 0);
    expect_utf8_error(embedded_nul, sizeof(embedded_nul), sizeof(embedded_nul));

    size_t line = 5, column = 5;
    assert(text_position_from_offset_bytes(NULL, 1, 0, &line, &column) ==
           TEXT_POSITION_ERR_ARGUMENT);
    assert(line == 0 && column == 0);

    char long_line[100000];
    for (size_t i = 0; i < sizeof(long_line); i++) long_line[i] = 'x';
    expect_bytes(long_line, sizeof(long_line), sizeof(long_line), 0,
                 sizeof(long_line));
    line = column = 5;
    assert(text_position_from_offset_bytes("x", 1, 0, NULL, &column) ==
           TEXT_POSITION_ERR_ARGUMENT && column == 0);
    line = column = 5;
    assert(text_position_from_offset_bytes("x", 1, SIZE_MAX, &line, &column) ==
           TEXT_POSITION_ERR_RANGE);
    assert(line == 0 && column == 0);
    line = column = 5;
    assert(text_position_from_offset_bytes("x", 1, 2, &line, &column) ==
           TEXT_POSITION_ERR_RANGE);
    assert(line == 0 && column == 0);

    puts("text position tests passed");
    return 0;
}
