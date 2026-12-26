#include "rope.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rope_test_fail_at(size_t);
void rope_test_reset(void);
size_t rope_test_calls(void);
int rope_test_check_invariants(const Rope *);
int rope_test_check_invariants_and_text(const Rope *, const char *, size_t);
int rope_test_invariant_negative_tests(void);
RopeResult rope_test_compute_replace_length(size_t, size_t, size_t, size_t,
                                            size_t *);

static Rope *make_rope(const char *text, size_t length)
{
    Rope *rope = NULL;
    assert(rope_from_text(text, length, &rope) == ROPE_OK);
    assert(rope_test_check_invariants(rope));
    return rope;
}

static void expect_text(Rope *rope, const char *expected, size_t length)
{
    char *actual = NULL;
    size_t actual_length = 0;
    assert(rope_test_check_invariants_and_text(rope, expected, length) == 1);
    assert(rope_test_check_invariants(rope));
    assert(rope_length(rope, &actual_length) == ROPE_OK);
    size_t reported_length = actual_length;
    assert(rope_extract(rope, 0, reported_length, &actual, &actual_length) == ROPE_OK);
    if (actual_length != length) {
        fprintf(stderr, "length mismatch: actual=%zu expected=%zu text=[%.*s]\n",
                actual_length, length, (int)actual_length, actual);
        abort();
    }
    assert(actual_length == length);
    if (memcmp(actual, expected, length) != 0) {
        fprintf(stderr, "text mismatch (length %zu): actual=[%.*s] expected=[%.*s]\n",
                length, (int)length, actual, (int)length, expected);
        abort();
    }
    free(actual);
}

static void expect_unchanged(Rope *rope, const char *expected, size_t length)
{
    expect_text(rope, expected, length);
}

static void insert_expect(const char *initial, size_t initial_length,
                          size_t pos, const char *insert, size_t insert_length,
                          const char *expected, size_t expected_length)
{
    Rope *rope = make_rope(initial, initial_length);
    assert(rope_insert(rope, pos, insert, insert_length) == ROPE_OK);
    expect_text(rope, expected, expected_length);
    rope_destroy(rope);
}

static void oom_sweep(const char *initial, size_t initial_length,
                      size_t pos, const char *insert, size_t insert_length)
{
    Rope *probe = make_rope(initial, initial_length);
    rope_test_reset();
    assert(rope_insert(probe, pos, insert, insert_length) == ROPE_OK);
    size_t total = rope_test_calls();
    rope_destroy(probe);
    assert(total != 0);

    for (size_t failure = 1; failure <= total; failure++) {
        Rope *rope = make_rope(initial, initial_length);
        rope_test_fail_at(failure);
        assert(rope_insert(rope, pos, insert, insert_length) == ROPE_ERR_ALLOC);
        rope_test_reset();
        expect_unchanged(rope, initial, initial_length);
        rope_destroy(rope);
    }
}

static void oom_from_text_sweep(const char *input, size_t input_length)
{
    Rope *probe = NULL;
    rope_test_reset();
    assert(rope_from_text(input, input_length, &probe) == ROPE_OK);
    size_t total = rope_test_calls();
    rope_destroy(probe);
    for (size_t failure = 1; failure <= total; failure++) {
        Rope *rope = NULL;
        rope_test_fail_at(failure);
        assert(rope_from_text(input, input_length, &rope) == ROPE_ERR_ALLOC);
        assert(rope == NULL);
        rope_test_reset();
    }
}

static void oom_delete_sweep(const char *initial, size_t initial_length,
                             size_t start, size_t end)
{
    Rope *probe = make_rope(initial, initial_length);
    rope_test_reset();
    assert(rope_delete(probe, start, end) == ROPE_OK);
    size_t total = rope_test_calls();
    rope_destroy(probe);

    for (size_t failure = 1; failure <= total; failure++) {
        Rope *rope = make_rope(initial, initial_length);
        rope_test_fail_at(failure);
        assert(rope_delete(rope, start, end) == ROPE_ERR_ALLOC);
        rope_test_reset();
        expect_unchanged(rope, initial, initial_length);
        rope_destroy(rope);
    }
}

static void oom_replace_sweep(const char *initial, size_t initial_length,
                              size_t start, size_t end,
                              const char *replacement, size_t replacement_length)
{
    Rope *probe = make_rope(initial, initial_length);
    rope_test_reset();
    assert(rope_replace(probe, start, end, replacement,
                        replacement_length) == ROPE_OK);
    size_t total = rope_test_calls();
    rope_destroy(probe);

    for (size_t failure = 1; failure <= total; failure++) {
        Rope *rope = make_rope(initial, initial_length);
        rope_test_fail_at(failure);
        assert(rope_replace(rope, start, end, replacement,
                            replacement_length) == ROPE_ERR_ALLOC);
        rope_test_reset();
        expect_unchanged(rope, initial, initial_length);
        rope_destroy(rope);
    }
}

static size_t next_utf8_boundary(const char *text, size_t length, size_t pos)
{
    unsigned char lead = (unsigned char)text[pos];
    size_t width = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    return pos + width <= length ? pos + width : length;
}

static void test_mixed_utf8_line_stress(void)
{
    static const char *const pieces[] = {
        "A", "\xc2\xa2", "\xe2\x82\xac", "\xf0\x9f\x98\x80",
        "e\xcc\x81", "\n", "\r\n", "Z"
    };
    char expected[2048] = "seed\n";
    size_t size = 5;
    Rope *rope = make_rope(expected, size);
    for (size_t op = 0; op < 240; op++) {
        size_t boundaries[2049];
        size_t count = 0;
        boundaries[count++] = 0;
        for (size_t pos = 0; pos < size;) {
            pos = next_utf8_boundary(expected, size, pos);
            boundaries[count++] = pos;
        }
        size_t a = (op * 17 + 3) % count;
        size_t start = boundaries[a];
        if (op % 3 == 0 || count < 2) {
            const char *piece = pieces[op % (sizeof(pieces) / sizeof(pieces[0]))];
            size_t add = strlen(piece);
            memmove(expected + start + add, expected + start, size - start);
            memcpy(expected + start, piece, add);
            assert(rope_insert(rope, start, piece, add) == ROPE_OK);
            size += add;
        } else {
            size_t b = a + 1 + (op % 3);
            if (b >= count) b = count - 1;
            size_t end = boundaries[b];
            if (end == start) end = boundaries[count - 1];
            if (op % 3 == 1) {
                assert(rope_delete(rope, start, end) == ROPE_OK);
                memmove(expected + start, expected + end, size - end);
                size -= end - start;
            } else {
                const char *piece = pieces[(op * 5 + 1) %
                                           (sizeof(pieces) / sizeof(pieces[0]))];
                size_t add = strlen(piece);
                memmove(expected + start + add, expected + end, size - end);
                memcpy(expected + start, piece, add);
                assert(rope_replace(rope, start, end, piece, add) == ROPE_OK);
                size = size - (end - start) + add;
            }
        }
        expect_text(rope, expected, size);
    }
    assert(rope_delete(rope, 0, size) == ROPE_OK);
    expect_text(rope, "", 0);
    const char rebuilt[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80\r\nend";
    assert(rope_insert(rope, 0, rebuilt, sizeof(rebuilt) - 1) == ROPE_OK);
    expect_text(rope, rebuilt, sizeof(rebuilt) - 1);
    rope_destroy(rope);
}

static void test_delete_replace(void)
{
    Rope *rope;
    char *input;
    size_t input_length;

    rope = make_rope("", 0);
    assert(rope_delete(rope, 0, 0) == ROPE_OK);
    assert(rope_delete(rope, 0, 1) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 1, 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 0, 0, NULL, 0) == ROPE_OK);
    assert(rope_replace(rope, 0, 0, "", 0) == ROPE_OK);
    assert(rope_replace(rope, 0, 0, "abcdefghijk", 11) == ROPE_OK);
    expect_text(rope, "abcdefghijk", 11);
    rope_destroy(rope);

    rope = make_rope("x", 1);
    assert(rope_delete(rope, 0, 1) == ROPE_OK);
    expect_text(rope, "", 0);
    assert(rope_extract(rope, 0, 0, &input, &input_length) == ROPE_OK);
    assert(input_length == 0 && input[0] == '\0');
    free(input);
    assert(rope_insert(rope, 0, "y", 1) == ROPE_OK);
    expect_text(rope, "y", 1);
    rope_destroy(rope);

    assert(rope_delete(NULL, 0, 0) == ROPE_ERR_ARGUMENT);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 1, 0) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 0, 17) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 17, 17) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 5, SIZE_MAX) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, SIZE_MAX, SIZE_MAX) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 0, 0) == ROPE_OK);
    assert(rope_delete(rope, 8, 8) == ROPE_OK);
    assert(rope_delete(rope, 5, 5) == ROPE_OK);
    assert(rope_delete(rope, 16, 16) == ROPE_OK);
    expect_unchanged(rope, "abcdefghijklmnop", 16);
    assert(rope_delete(rope, 0, 1) == ROPE_OK);
    expect_text(rope, "bcdefghijklmnop", 15);
    rope_destroy(rope);

    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 3, 4) == ROPE_OK);
    expect_text(rope, "abcefghijklmnop", 15);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 7, 8) == ROPE_OK);
    expect_text(rope, "abcdefgijklmnop", 15);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 15, 16) == ROPE_OK);
    expect_text(rope, "abcdefghijklmno", 15);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 0, 1) == ROPE_OK);
    expect_text(rope, "bcdefghijklmnop", 15);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 8, 9) == ROPE_OK);
    expect_text(rope, "abcdefghjklmnop", 15);
    rope_destroy(rope);

    rope = make_rope("abcdefghijklmnopqrstuvwxyz0123456789", 36);
    assert(rope_delete(rope, 8, 16) == ROPE_OK);
    expect_text(rope, "abcdefghqrstuvwxyz0123456789", 28);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnopqrstuvwxyz0123456789", 36);
    assert(rope_delete(rope, 8, 24) == ROPE_OK);
    expect_text(rope, "abcdefghyz0123456789", 20);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnopqrstuvwxyz0123456789", 36);
    assert(rope_delete(rope, 5, 29) == ROPE_OK);
    expect_text(rope, "abcde3456789", 12);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnopqrstuvwxyz0123456789", 36);
    assert(rope_delete(rope, 3, 32) == ROPE_OK);
    expect_text(rope, "abc6789", 7);
    rope_destroy(rope);

    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 0, 8) == ROPE_OK);
    expect_text(rope, "ijklmnop", 8);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_delete(rope, 8, 16) == ROPE_OK);
    expect_text(rope, "abcdefgh", 8);
    rope_destroy(rope);
    rope = make_rope("abcdefghijklmnopqrstuvwxyz0123456789", 36);
    assert(rope_delete(rope, 0, 36) == ROPE_OK);
    expect_text(rope, "", 0);
    rope_destroy(rope);

    {
        const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
        const size_t interior[] = { 2, 4, 5, 7, 8, 9 };
        rope = make_rope(utf, sizeof(utf) - 1);
        assert(rope_delete(rope, 1, 3) == ROPE_OK);
        expect_text(rope, "A\xe2\x82\xac\xf0\x9f\x98\x80Z", 9);
        rope_destroy(rope);
        rope = make_rope("e\xcc\x81!", 4);
        assert(rope_delete(rope, 1, 3) == ROPE_OK);
        expect_text(rope, "e!", 2);
        rope_destroy(rope);
        rope = make_rope("123456\xf0\x9f\x98\x80" "abc", 13);
        assert(rope_delete(rope, 6, 10) == ROPE_OK);
        expect_text(rope, "123456abc", 9);
        rope_destroy(rope);
        rope = make_rope(utf, sizeof(utf) - 1);
        for (size_t i = 0; i < sizeof(interior) / sizeof(interior[0]); i++) {
            assert(rope_delete(rope, interior[i], interior[i]) == ROPE_ERR_UTF8);
            assert(rope_delete(rope, interior[i], interior[i] + 1) == ROPE_ERR_UTF8);
            assert(rope_delete(rope, 0, interior[i]) == ROPE_ERR_UTF8);
            expect_unchanged(rope, utf, sizeof(utf) - 1);
        }
        rope_destroy(rope);
    }
    rope = make_rope("a\r\nb\n\n", 6);
    assert(rope_delete(rope, 1, 2) == ROPE_OK);
    expect_text(rope, "a\nb\n\n", 5);
    rope_destroy(rope);
    rope = make_rope("a\r\nb\n\n", 6);
    assert(rope_delete(rope, 2, 3) == ROPE_OK);
    expect_text(rope, "a\rb\n\n", 5);
    rope_destroy(rope);
    rope = make_rope("a\r\nb\n\n", 6);
    assert(rope_delete(rope, 1, 3) == ROPE_OK);
    expect_text(rope, "ab\n\n", 4);
    rope_destroy(rope);
    rope = make_rope("\nleading\n", 9);
    assert(rope_delete(rope, 0, 1) == ROPE_OK);
    expect_text(rope, "leading\n", 8);
    assert(rope_delete(rope, 7, 8) == ROPE_OK);
    expect_text(rope, "leading", 7);
    rope_destroy(rope);

    assert(rope_replace(NULL, 0, 0, NULL, 0) == ROPE_ERR_ARGUMENT);
    rope = make_rope("abcdefghijk", 11);
    assert(rope_replace(rope, 2, 5, NULL, 1) == ROPE_ERR_ARGUMENT);
    assert(rope_replace(rope, 7, 3, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 0, 12, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 5, SIZE_MAX, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 2, 5, "\x80", 1) == ROPE_ERR_UTF8);
    {
        const char nul_bad[] = { (char)0xc0, 0 };
        assert(rope_replace(rope, 2, 5, nul_bad, sizeof(nul_bad)) == ROPE_ERR_NUL);
    }
    assert(rope_replace(rope, 2, 5, "\xc0\xaf", 2) == ROPE_ERR_UTF8);
    assert(rope_replace(rope, 2, 5, "x", SIZE_MAX) == ROPE_ERR_LIMIT);
    expect_unchanged(rope, "abcdefghijk", 11);
    assert(rope_replace(rope, 3, 3, "x", 1) == ROPE_OK);
    expect_text(rope, "abcxdefghijk", 12);
    assert(rope_replace(rope, 3, 4, "", 0) == ROPE_OK);
    expect_text(rope, "abcdefghijk", 11);
    assert(rope_replace(rope, 1, 4, NULL, 0) == ROPE_OK);
    expect_text(rope, "aefghijk", 8);
    assert(rope_replace(rope, 1, 3, "", 0) == ROPE_OK);
    expect_text(rope, "aghijk", 6);
    rope_destroy(rope);

    {
        const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
        const size_t interior[] = { 2, 4, 5, 7, 8, 9 };
        rope = make_rope(utf, sizeof(utf) - 1);
        for (size_t i = 0; i < sizeof(interior) / sizeof(interior[0]); i++) {
            assert(rope_replace(rope, interior[i], interior[i], "x", 1) ==
                   ROPE_ERR_UTF8);
            assert(rope_replace(rope, 0, interior[i], "x", 1) ==
                   ROPE_ERR_UTF8);
            assert(rope_replace(rope, interior[i], sizeof(utf) - 1, "x", 1) ==
                   ROPE_ERR_UTF8);
            expect_unchanged(rope, utf, sizeof(utf) - 1);
        }
        rope_destroy(rope);
    }

    rope = make_rope("abcdefghijklmnop", 16);
    assert(rope_replace(rope, 2, 4, "XY", 2) == ROPE_OK);
    expect_text(rope, "abXYefghijklmnop", 16);
    assert(rope_replace(rope, 2, 4, "Q", 1) == ROPE_OK);
    expect_text(rope, "abQefghijklmnop", 15);
    assert(rope_replace(rope, 2, 3, "0123456789", 10) == ROPE_OK);
    expect_text(rope, "ab0123456789efghijklmnop", 24);
    assert(rope_replace(rope, 0, 24, "z", 1) == ROPE_OK);
    expect_text(rope, "z", 1);
    assert(rope_replace(rope, 0, 1, NULL, 0) == ROPE_OK);
    expect_text(rope, "", 0);
    rope_destroy(rope);

    {
        const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
        rope = make_rope(utf, sizeof(utf) - 1);
        assert(rope_replace(rope, 1, 3, "\xf0\x9f\x98\x80", 4) == ROPE_OK);
        expect_text(rope, "A\xf0\x9f\x98\x80\xe2\x82\xac\xf0\x9f\x98\x80Z", 13);
        assert(rope_replace(rope, 1, 5, "x", 1) == ROPE_OK);
        expect_text(rope, "Ax\xe2\x82\xac\xf0\x9f\x98\x80Z", 10);
        rope_destroy(rope);
    }
    rope = make_rope("a\r\nb", 4);
    assert(rope_replace(rope, 1, 2, "X", 1) == ROPE_OK);
    expect_text(rope, "aX\nb", 4);
    assert(rope_replace(rope, 2, 3, "Y", 1) == ROPE_OK);
    expect_text(rope, "aXYb", 4);
    assert(rope_replace(rope, 1, 3, "\n", 1) == ROPE_OK);
    expect_text(rope, "a\nb", 3);
    rope_destroy(rope);
    rope = make_rope("e\xcc\x81!", 4);
    assert(rope_replace(rope, 1, 3, "\xcc\x80", 2) == ROPE_OK);
    expect_text(rope, "e\xcc\x80!", 4);
    rope_destroy(rope);
    rope = make_rope("123456\xf0\x9f\x98\x80" "abc", 13);
    assert(rope_replace(rope, 6, 10, "\xe2\x82\xac", 3) == ROPE_OK);
    expect_text(rope, "123456\xe2\x82\xac" "abc", 12);
    assert(rope_replace(rope, 6, 9, "\xf0\x9f\x98\x80", 4) == ROPE_OK);
    expect_text(rope, "123456\xf0\x9f\x98\x80" "abc", 13);
    rope_destroy(rope);

    rope = make_rope("abcdef", 6);
    assert(rope_extract(rope, 1, 4, &input, &input_length) == ROPE_OK);
    assert(rope_replace(rope, 2, 5, input, input_length) == ROPE_OK);
    memset(input, 'z', input_length);
    free(input);
    expect_text(rope, "abbcdf", 6);
    rope_destroy(rope);

    {
        size_t result = 0;
        assert(rope_test_compute_replace_length(ROPE_MAX_BYTES, 0,
                    ROPE_MAX_BYTES, ROPE_MAX_BYTES, &result) == ROPE_OK);
        assert(result == ROPE_MAX_BYTES);
        assert(rope_test_compute_replace_length(ROPE_MAX_BYTES, 0, 1, 1,
                    &result) == ROPE_OK && result == ROPE_MAX_BYTES);
        assert(rope_test_compute_replace_length(ROPE_MAX_BYTES, 0, 1, 2,
                    &result) == ROPE_ERR_LIMIT);
        assert(rope_test_compute_replace_length(SIZE_MAX, 5, SIZE_MAX,
                    SIZE_MAX, &result) == ROPE_ERR_LIMIT);
        assert(rope_test_compute_replace_length(SIZE_MAX, SIZE_MAX,
                    SIZE_MAX, SIZE_MAX, &result) == ROPE_ERR_LIMIT);
    }

    oom_delete_sweep("abcdefgh", 8, 3, 5);
    oom_delete_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36, 5, 29);
    oom_delete_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36, 8, 24);
    oom_delete_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36, 0, 13);
    oom_delete_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36, 7, 36);
    oom_replace_sweep("", 0, 0, 0, "abcdefghijk", 11);
    oom_replace_sweep("abcdefgh", 8, 2, 6, "X", 1);
    oom_replace_sweep("abcdefgh", 8, 2, 4, "XY", 2);
    oom_replace_sweep("abcdefgh", 8, 2, 3, "0123456789", 10);
    oom_replace_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36,
                      5, 29, "0123456789abcdef", 16);
    oom_replace_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36,
                      0, 36, "replacement text", 16);
    oom_replace_sweep("abcdefghijklmnopqrstuvwxyz0123456789", 36,
                      0, 36, NULL, 0);
    {
        const char tall[] =
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz";
        oom_delete_sweep(tall, sizeof(tall) - 1, 31, 78);
        oom_replace_sweep(tall, sizeof(tall) - 1, 31, 78,
                          "0123456789abcdef0123456789", 26);
        oom_replace_sweep(tall, sizeof(tall) - 1, 8, 8,
                          "0123456789abcdef", 16);
    }

    {
        char expected[4096] = "seed";
        size_t size = 4;
        rope = make_rope(expected, size);
        for (size_t i = 0; i < 600; i++) {
            if (i % 3 == 0 || size == 0) {
                size_t pos = size == 0 ? 0 : (i * 37) % (size + 1);
                char value = (char)('a' + i % 26);
                memmove(expected + pos + 1, expected + pos, size - pos);
                expected[pos] = value;
                assert(rope_insert(rope, pos, &value, 1) == ROPE_OK);
                size++;
            } else if (i % 3 == 1) {
                size_t pos = (i * 19) % size;
                assert(rope_delete(rope, pos, pos + 1) == ROPE_OK);
                memmove(expected + pos, expected + pos + 1, size - pos - 1);
                size--;
            } else {
                size_t pos = (i * 11) % size;
                assert(rope_replace(rope, pos, pos + 1, "XY", 2) == ROPE_OK);
                memmove(expected + pos + 2, expected + pos + 1, size - pos - 1);
                expected[pos] = 'X';
                expected[pos + 1] = 'Y';
                size++;
            }
            expect_text(rope, expected, size);
        }
        while (size != 0) {
            assert(rope_delete(rope, 0, size) == ROPE_OK);
            size = 0;
            expect_text(rope, "", 0);
        }
        assert(rope_insert(rope, 0, "rebuilt", 7) == ROPE_OK);
        expect_text(rope, "rebuilt", 7);
        rope_destroy(rope);
    }
}

int main(void)
{
    Rope *rope = NULL;
    char *text = NULL;
    size_t length = 0;

    rope_test_reset();
    assert(rope_test_invariant_negative_tests());
    test_mixed_utf8_line_stress();
    assert(rope_create(&rope) == ROPE_OK);
    assert(rope_test_check_invariants(rope));
    assert(rope_insert(rope, 0, NULL, 0) == ROPE_OK);
    assert(rope_insert(rope, 0, "", 0) == ROPE_OK);
    assert(rope_insert(rope, 1, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_insert(rope, 0, "abc", 3) == ROPE_OK);
    expect_text(rope, "abc", 3);
    assert(rope_insert(rope, 4, "x", 1) == ROPE_ERR_RANGE);
    expect_unchanged(rope, "abc", 3);
    rope_destroy(rope);

    insert_expect("abcd", 4, 0, "X", 1, "Xabcd", 5);
    insert_expect("abcd", 4, 4, "X", 1, "abcdX", 5);
    insert_expect("abcdefghijklmnop", 16, 8, "X", 1,
                  "abcdefghXijklmnop", 17);
    insert_expect("abcdefghijkl", 12, 5, "X", 1,
                  "abcdeXfghijkl", 13);
    insert_expect("abcdefghijklmnop", 16, 0, "0123456789", 10,
                  "0123456789abcdefghijklmnop", 26);
    insert_expect("abcdefghijklmnop", 16, 8, "0123456789", 10,
                  "abcdefgh0123456789ijklmnop", 26);
    insert_expect("abcdefghijklmnop", 16, 16, "0123456789", 10,
                  "abcdefghijklmnop0123456789", 26);

    {
        const char source[] = "a\r\nb\n\n";
        insert_expect(source, sizeof(source) - 1, 2, "X", 1,
                      "a\rX\nb\n\n", sizeof(source));
    }
    {
        const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
        insert_expect(utf, sizeof(utf) - 1, 0, "\xf0\x9f\x98\x80", 4,
                      "\xf0\x9f\x98\x80" "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80" "Z", 15);
        insert_expect(utf, sizeof(utf) - 1, sizeof(utf) - 1, "\xc2\xa2", 2,
                      "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z\xc2\xa2", 13);
        insert_expect(utf, sizeof(utf) - 1, 1, "\xcc\x81", 2,
                      "A\xcc\x81\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z", 13);
    }
    {
        const char straddle[] = "123456\xf0\x9f\x98\x80" "abc";
        insert_expect(straddle, sizeof(straddle) - 1, 6, "X", 1,
                      "123456X\xf0\x9f\x98\x80" "abc", sizeof(straddle));
    }

    {
        const char utf[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80Z";
        const size_t interior[] = { 2, 4, 5, 7, 8, 9 };
        for (size_t i = 0; i < sizeof(interior) / sizeof(interior[0]); i++) {
            rope = make_rope(utf, sizeof(utf) - 1);
            assert(rope_insert(rope, interior[i], "x", 1) == ROPE_ERR_UTF8);
            expect_unchanged(rope, utf, sizeof(utf) - 1);
            assert(rope_insert(rope, interior[i], NULL, 0) == ROPE_ERR_UTF8);
            expect_unchanged(rope, utf, sizeof(utf) - 1);
            rope_destroy(rope);
        }
    }

    {
        const char *bad[] = { "\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                              "\x80", "\xe2\x82" };
        const size_t sizes[] = { 2, 3, 4, 1, 2 };
        rope = make_rope("safe", 4);
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            assert(rope_insert(rope, 2, bad[i], sizes[i]) == ROPE_ERR_UTF8);
            expect_unchanged(rope, "safe", 4);
        }
        const char nul_bad[] = { (char)0xc0, 0 };
        assert(rope_insert(rope, 2, nul_bad, sizeof(nul_bad)) == ROPE_ERR_NUL);
        assert(rope_insert(rope, 2, NULL, 1) == ROPE_ERR_ARGUMENT);
        assert(rope_insert(NULL, 0, NULL, 0) == ROPE_ERR_ARGUMENT);
        assert(rope_insert(rope, SIZE_MAX, "x", 1) == ROPE_ERR_RANGE);
        assert(rope_insert(rope, 0, "x", SIZE_MAX) == ROPE_ERR_LIMIT);
        expect_unchanged(rope, "safe", 4);
        rope_destroy(rope);
    }

    {
        char caller[] = "owned";
        rope = make_rope("base", 4);
        assert(rope_insert(rope, 4, caller, 5) == ROPE_OK);
        memset(caller, 'z', sizeof(caller));
        expect_text(rope, "baseowned", 9);
        assert(rope_extract(rope, 4, 9, &text, &length) == ROPE_OK);
        assert(rope_insert(rope, 0, text, length) == ROPE_OK);
        free(text);
        expect_text(rope, "ownedbaseowned", 14);
        rope_destroy(rope);
    }

    oom_sweep("", 0, 0, "x", 1);
    oom_sweep("", 0, 0, "0123456789abcdef", 16);
    oom_sweep("abc", 3, 1, "x", 1);
    oom_sweep("abcdefghijklmnop", 16, 0, "x", 1);
    oom_sweep("abcdefghijklmnop", 16, 8, "x", 1);
    oom_sweep("abcdefghijklmnop", 16, 16, "x", 1);
    oom_sweep("abcdefghijklmnop", 16, 0, "0123456789", 10);
    oom_sweep("abcdefghijklmnop", 16, 8, "0123456789", 10);
    oom_sweep("abcdefghijklmnop", 16, 16, "0123456789", 10);
    oom_sweep("abcdefghijklmnop", 16, 5, "0123456789", 10);
    {
        const char tall[] =
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz";
        oom_sweep(tall, sizeof(tall) - 1, 0, "x", 1);
        oom_sweep(tall, sizeof(tall) - 1, 53, "0123456789", 10);
    }

    {
        char expected[2048] = "seed";
        size_t size = 4;
        rope = make_rope(expected, size);
        for (size_t pass = 0; pass < 3; pass++) {
            for (size_t i = 0; i < 500; i++) {
                size_t pos = pass == 0 ? 0 : pass == 1 ? size : size / 2;
                memmove(expected + pos + 1, expected + pos, size - pos);
                expected[pos] = (char)('a' + i % 26);
                assert(rope_insert(rope, pos, &expected[pos], 1) == ROPE_OK);
                size++;
                expect_text(rope, expected, size);
            }
        }
        rope_destroy(rope);
    }

    rope_test_reset();
    assert(rope_from_text("abcdefghijk", 11, &rope) == ROPE_OK);
    rope_destroy(rope);
    oom_from_text_sweep("abcdefghijk", 11);
    rope_test_reset();
    assert(rope_from_text("abcdefghijk", 11, &rope) == ROPE_OK);
    rope_test_reset();
    assert(rope_extract(rope, 0, 0, &text, &length) == ROPE_OK);
    free(text);
    rope_destroy(rope);
    test_delete_replace();
    puts("rope tests passed");
    return 0;
}
