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
    assert(rope_test_check_invariants(rope));
    assert(rope_length(rope, &actual_length) == ROPE_OK);
    assert(actual_length == length);
    assert(rope_extract(rope, 0, length, &actual, &actual_length) == ROPE_OK);
    assert(actual_length == length);
    assert(memcmp(actual, expected, length) == 0);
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

int main(void)
{
    Rope *rope = NULL;
    char *text = NULL;
    size_t length = 0;

    rope_test_reset();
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
    puts("rope tests passed");
    return 0;
}
