#include "rope.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ROPE_LEAF_MAX
#define ROPE_LEAF_MAX 256u
#endif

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

typedef struct {
    char *bytes;
    size_t length;
    size_t capacity;
} ReferenceText;

static uint64_t random_next(uint64_t *state)
{
    uint64_t value = (*state += UINT64_C(0x9e3779b97f4a7c15));
    value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
    return value ^ (value >> 31);
}

static void random_failure(uint64_t seed, size_t step, const char *operation,
                           size_t start, size_t end, size_t text_length,
                           RopeResult expected, RopeResult actual,
                           const ReferenceText *reference, const Rope *rope)
{
    size_t actual_length = 0;
    RopeResult length_result = rope_length(rope, &actual_length);
    char *actual_text = NULL;
    size_t extracted_length = 0;
    RopeResult extract_result = rope_extract(rope, 0, actual_length,
                                              &actual_text, &extracted_length);
    fprintf(stderr,
            "random rope failure seed=%llu step=%zu op=%s start=%zu end=%zu text_len=%zu expected_result=%d actual_result=%d length_result=%d expected_len=%zu actual_len=%zu extract_result=%d actual_bytes=",
            (unsigned long long)seed, step, operation, start, end, text_length,
            (int)expected, (int)actual, (int)length_result,
            reference->length, actual_length, (int)extract_result);
    if (actual_text != NULL) {
        for (size_t i = 0; i < extracted_length; i++)
            fprintf(stderr, "%02x", (unsigned char)actual_text[i]);
    }
    fprintf(stderr, " expected_bytes=");
    for (size_t i = 0; i < reference->length; i++)
        fprintf(stderr, "%02x", (unsigned char)reference->bytes[i]);
    fputc('\n', stderr);
    free(actual_text);
    abort();
}

static void random_check(uint64_t seed, size_t step, const char *operation,
                         size_t start, size_t end, size_t text_length,
                         RopeResult expected, RopeResult actual,
                         Rope *rope, const ReferenceText *reference)
{
    if (actual != expected ||
        !rope_test_check_invariants_and_text(rope, reference->bytes,
                                             reference->length)) {
        random_failure(seed, step, operation, start, end, text_length,
                       expected, actual, reference, rope);
    }
}

static void reference_reserve(ReferenceText *reference, size_t needed)
{
    if (needed <= reference->capacity) return;
    size_t capacity = reference->capacity == 0 ? 64 : reference->capacity;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2) abort();
        capacity *= 2;
    }
    char *bytes = realloc(reference->bytes, capacity);
    if (bytes == NULL) abort();
    reference->bytes = bytes;
    reference->capacity = capacity;
}

static void reference_edit(ReferenceText *reference, size_t start, size_t end,
                           const char *text, size_t text_length)
{
    size_t retained = reference->length - (end - start);
    reference_reserve(reference, retained + text_length + 1);
    memmove(reference->bytes + start + text_length,
            reference->bytes + end, reference->length - end);
    if (text_length != 0) memcpy(reference->bytes + start, text, text_length);
    reference->length = retained + text_length;
    reference->bytes[reference->length] = '\0';
}

static size_t collect_boundaries(const ReferenceText *reference,
                                 size_t *boundaries)
{
    size_t count = 0;
    boundaries[count++] = 0;
    size_t pos = 0;
    while (pos < reference->length) {
        pos = next_utf8_boundary(reference->bytes, reference->length, pos);
        boundaries[count++] = pos;
    }
    return count;
}

static void test_seeded_random(uint64_t seed)
{
    static const char *const pieces[] = {
        "", "A", "\xc2\xa2", "\xe2\x82\xac", "\xf0\x9f\x98\x80",
        "e\xcc\x81", "\n", "\r", "\r\n", "line\none\nline",
        "0123456789abcdef0123456789abcdef"
    };
    const size_t limit = ROPE_LEAF_MAX == 8 ? 512 : 1400;
    char *initial = malloc(limit + 1);
    size_t *boundaries = malloc((limit + 2) * sizeof(*boundaries));
    if (initial == NULL || boundaries == NULL) abort();
    size_t initial_length = ROPE_LEAF_MAX == 8 ? 320 : 1100;
    for (size_t i = 0; i < initial_length; i++)
        initial[i] = i % 29 == 28 ? '\n' : (char)('a' + i % 26);
    initial[initial_length] = '\0';
    ReferenceText reference = { NULL, 0, 0 };
    reference_reserve(&reference, initial_length + 1);
    memcpy(reference.bytes, initial, initial_length + 1);
    reference.length = initial_length;
    Rope *rope = make_rope(initial, initial_length);
    uint64_t state = seed;

    for (size_t step = 0; step < 750; step++) {
        size_t count = collect_boundaries(&reference, boundaries);
        size_t a = (size_t)(random_next(&state) % count);
        size_t start = boundaries[a];
        size_t b = a + (size_t)(random_next(&state) % (count - a));
        size_t end = boundaries[b];
        unsigned action = (unsigned)(random_next(&state) % 10);
        if (step % 71 == 70) {
            action = 5;
            start = 0;
            end = reference.length;
        }
        const char *piece = pieces[random_next(&state) %
                                   (sizeof(pieces) / sizeof(pieces[0]))];
        size_t piece_length = strlen(piece);
        RopeResult result;
        const char *operation;

        if (step % 11 == 10) {
            static const char malformed[] = { (char)0xed, (char)0xa0, (char)0x80 };
            static const char embedded_nul[] = { 'x', '\0', 'y' };
            switch (step % 7) {
            case 0:
                operation = "invalid-reversed-delete";
                result = rope_delete(rope, reference.length, 0);
                random_check(seed, step, operation, reference.length, 0, 0,
                             ROPE_ERR_RANGE, result, rope, &reference);
                break;
            case 1:
                operation = "invalid-overflow-extract";
                {
                    char *output = (char *)1;
                    size_t output_length = SIZE_MAX;
                    result = rope_extract(rope, 1, SIZE_MAX, &output,
                                          &output_length);
                    if (result != ROPE_ERR_RANGE || output != NULL ||
                        output_length != 0)
                        random_failure(seed, step, operation, 1, SIZE_MAX, 0,
                                       ROPE_ERR_RANGE, result, &reference, rope);
                }
                random_check(seed, step, operation, 1, SIZE_MAX, 0,
                             ROPE_ERR_RANGE, result, rope, &reference);
                break;
            case 2:
                operation = "invalid-malformed-replace";
                result = rope_replace(rope, start, end, malformed,
                                      sizeof(malformed));
                random_check(seed, step, operation, start, end,
                             sizeof(malformed), ROPE_ERR_UTF8, result,
                             rope, &reference);
                break;
            case 3:
                operation = "invalid-nul-insert";
                result = rope_insert(rope, start, embedded_nul,
                                     sizeof(embedded_nul));
                random_check(seed, step, operation, start, start,
                             sizeof(embedded_nul), ROPE_ERR_NUL, result,
                             rope, &reference);
                break;
            case 4:
                operation = "invalid-null-insert";
                result = rope_insert(rope, start, NULL, 1);
                random_check(seed, step, operation, start, start, 1,
                             ROPE_ERR_ARGUMENT, result, rope, &reference);
                break;
            case 5:
                operation = "invalid-size-max-insert";
                result = rope_insert(rope, SIZE_MAX, "x", 1);
                random_check(seed, step, operation, SIZE_MAX, SIZE_MAX, 1,
                             ROPE_ERR_RANGE, result, rope, &reference);
                break;
            default:
                {
                    size_t interior = 0;
                    for (size_t i = 1; i < reference.length; i++) {
                        if (((unsigned char)reference.bytes[i] & 0xc0u) == 0x80u) {
                            interior = i;
                            break;
                        }
                    }
                    if (interior != 0) {
                        operation = "invalid-interior-delete";
                        result = rope_delete(rope, interior, interior);
                        random_check(seed, step, operation, interior, interior,
                                     0, ROPE_ERR_UTF8, result, rope, &reference);
                    } else {
                        operation = "invalid-malformed-replace-fallback";
                        result = rope_replace(rope, start, end, malformed,
                                              sizeof(malformed));
                        random_check(seed, step, operation, start, end,
                                     sizeof(malformed), ROPE_ERR_UTF8,
                                     result, rope, &reference);
                    }
                }
                break;
            }
        } else if (action <= 3 && reference.length + piece_length <= limit) {
            operation = "insert";
            result = rope_insert(rope, start, piece, piece_length);
            if (result != ROPE_OK)
                random_failure(seed, step, operation, start, start,
                               piece_length, ROPE_OK, result, &reference, rope);
            reference_edit(&reference, start, start, piece, piece_length);
        } else if (action <= 5) {
            operation = "delete";
            result = rope_delete(rope, start, end);
            if (result != ROPE_OK)
                random_failure(seed, step, operation, start, end, 0,
                               ROPE_OK, result, &reference, rope);
            reference_edit(&reference, start, end, NULL, 0);
        } else if (action <= 7 && reference.length - (end - start) +
                   piece_length <= limit) {
            operation = "replace";
            result = rope_replace(rope, start, end, piece, piece_length);
            if (result != ROPE_OK)
                random_failure(seed, step, operation, start, end,
                               piece_length, ROPE_OK, result, &reference, rope);
            reference_edit(&reference, start, end, piece, piece_length);
        } else {
            operation = "extract";
            char *actual = NULL;
            size_t actual_length = 0;
            result = rope_extract(rope, start, end, &actual, &actual_length);
            if (result != ROPE_OK || actual_length != end - start ||
                memcmp(actual, reference.bytes + start, actual_length) != 0) {
                random_failure(seed, step, operation, start, end, 0,
                               ROPE_OK, result, &reference, rope);
            }
            free(actual);
        }
        random_check(seed, step, operation, start, end, piece_length,
                     ROPE_OK, ROPE_OK, rope, &reference);
    }
    rope_destroy(rope);
    free(reference.bytes);
    free(boundaries);
    free(initial);
}

static void test_lifecycle_and_extract_contract(void)
{
    Rope *rope = (Rope *)1;
    size_t length = 99;
    char *text = (char *)1;

    assert(rope_create(&rope) == ROPE_OK && rope != NULL);
    assert(rope_length(rope, &length) == ROPE_OK && length == 0);
    rope_destroy(rope);
    rope_destroy(NULL);

    rope = (Rope *)1;
    assert(rope_from_text(NULL, 0, &rope) == ROPE_OK && rope != NULL);
    Rope *empty_from_null = rope;
    rope = (Rope *)1;
    assert(rope_from_text("", 0, &rope) == ROPE_OK && rope != NULL);
    assert(rope_length(rope, &length) == ROPE_OK && length == 0);
    assert(rope_test_check_invariants_and_text(rope, "", 0));
    rope_destroy(empty_from_null);
    rope_destroy(rope);

    rope_test_fail_at(1);
    rope = (Rope *)1;
    assert(rope_create(&rope) == ROPE_ERR_ALLOC && rope == NULL);
    rope_test_reset();

    rope = (Rope *)1;
    assert(rope_from_text(NULL, 1, &rope) == ROPE_ERR_ARGUMENT && rope == NULL);
    rope = (Rope *)1;
    assert(rope_from_text("x", ROPE_MAX_BYTES + 1, &rope) == ROPE_ERR_LIMIT &&
           rope == NULL);
    rope = (Rope *)1;
    assert(rope_from_text("x", SIZE_MAX, &rope) == ROPE_ERR_LIMIT && rope == NULL);
    {
        const char nul[] = { (char)0xc0, 0 };
        const char *invalid[] = {
            "\xed\xa0\x80", "\xc0\xaf", "\xf4\x90\x80\x80",
            "\x80", "\xe2\x82"
        };
        const size_t sizes[] = { 3, 2, 4, 1, 2 };
        rope = (Rope *)1;
        assert(rope_from_text(nul, sizeof(nul), &rope) == ROPE_ERR_NUL &&
               rope == NULL);
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            rope = (Rope *)1;
            assert(rope_from_text(invalid[i], sizes[i], &rope) == ROPE_ERR_UTF8);
            assert(rope == NULL);
        }
    }

    length = 99;
    assert(rope_length(NULL, &length) == ROPE_ERR_ARGUMENT && length == 0);
    assert(rope_create(NULL) == ROPE_ERR_ARGUMENT);
    rope = make_rope("abc", 3);
    assert(rope_length(rope, NULL) == ROPE_ERR_ARGUMENT);
    text = (char *)1;
    length = 99;
    assert(rope_extract(rope, 0, 0, &text, &length) == ROPE_OK);
    assert(text != NULL && text[0] == '\0' && length == 0);
    free(text);

    const char contents[] = "ab\r\ncd0123456789";
    rope_destroy(rope);
    rope = make_rope(contents, sizeof(contents) - 1);
    const size_t empty_ranges[] = { 0, 3, ROPE_LEAF_MAX, sizeof(contents) - 1 };
    for (size_t i = 0; i < sizeof(empty_ranges) / sizeof(empty_ranges[0]); i++) {
        size_t pos = empty_ranges[i];
        if (pos > sizeof(contents) - 1) pos = sizeof(contents) - 1;
        text = NULL;
        length = SIZE_MAX;
        assert(rope_extract(rope, pos, pos, &text, &length) == ROPE_OK);
        assert(text != NULL && text[0] == '\0' && length == 0);
        free(text);
    }
    assert(rope_extract(rope, 2, 3, &text, &length) == ROPE_OK);
    assert(length == 1 && text[0] == '\r');
    free(text);
    assert(rope_extract(rope, 3, 4, &text, &length) == ROPE_OK);
    assert(length == 1 && text[0] == '\n');
    free(text);

    const char utf[] = "A\xc2\xa2\xe2\x82\xacZ";
    rope_destroy(rope);
    rope = make_rope(utf, sizeof(utf) - 1);
    const size_t interior = 2;
    const size_t starts[] = { interior, interior };
    const size_t ends[] = { interior, sizeof(utf) - 1 };
    for (size_t i = 0; i < 2; i++) {
        text = (char *)1;
        length = 99;
        assert(rope_extract(rope, starts[i], ends[i], &text, &length) ==
               ROPE_ERR_UTF8);
        assert(text == NULL && length == 0);
    }
    text = (char *)1;
    length = 99;
    assert(rope_extract(rope, 0, interior, &text, &length) == ROPE_ERR_UTF8);
    assert(text == NULL && length == 0);
    assert(rope_extract(rope, 1, 2, NULL, &length) == ROPE_ERR_ARGUMENT &&
           length == 0);
    text = (char *)1;
    assert(rope_extract(rope, 1, 2, &text, NULL) == ROPE_ERR_ARGUMENT &&
           text == NULL);
    const size_t bad_starts[] = { 5, SIZE_MAX, SIZE_MAX - 2, 1 };
    const size_t bad_ends[] = { 4, SIZE_MAX, SIZE_MAX - 1, SIZE_MAX };
    for (size_t i = 0; i < sizeof(bad_starts) / sizeof(bad_starts[0]); i++) {
        text = (char *)1;
        length = 99;
        assert(rope_extract(rope, bad_starts[i], bad_ends[i], &text, &length) ==
               ROPE_ERR_RANGE);
        assert(text == NULL && length == 0);
    }
    assert(rope_extract(rope, 0, sizeof(utf), &text, &length) == ROPE_ERR_RANGE);
    assert(text == NULL && length == 0);

    rope_destroy(rope);
    rope = make_rope("abcdefgh", 8);
    assert(rope_delete(rope, 8, 0) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, SIZE_MAX, 0) == ROPE_ERR_RANGE);
    assert(rope_delete(rope, 0, 9) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 8, 0, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, 1, SIZE_MAX, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_replace(rope, SIZE_MAX - 2, SIZE_MAX - 1, "x", 1) ==
           ROPE_ERR_RANGE);
    assert(rope_replace(rope, 0, 0, "x", ROPE_MAX_BYTES + 1) ==
           ROPE_ERR_LIMIT);
    assert(rope_insert(rope, 9, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_insert(rope, 0, "x", ROPE_MAX_BYTES + 1) == ROPE_ERR_LIMIT);
    expect_unchanged(rope, "abcdefgh", 8);

    char cross_leaf[ROPE_LEAF_MAX * 3 + 2];
    memset(cross_leaf, 'c', sizeof(cross_leaf) - 1);
    cross_leaf[sizeof(cross_leaf) - 1] = '\0';
    const char *oom_inputs[] = { "", "single leaf", cross_leaf };
    const size_t oom_lengths[] = { 0, 11, sizeof(cross_leaf) - 1 };
    rope_destroy(rope);
    rope = NULL;
    for (size_t i = 0; i < 3; i++) {
        rope = make_rope(oom_inputs[i], oom_lengths[i]);
        text = (char *)1;
        length = 99;
        rope_test_fail_at(1);
        assert(rope_extract(rope, 0, oom_lengths[i], &text, &length) ==
               ROPE_ERR_ALLOC);
        assert(text == NULL && length == 0);
        rope_test_reset();
        rope_destroy(rope);
    }
}

static void test_insert_and_multiline_contract(void)
{
    char initial[ROPE_LEAF_MAX * 3 + 4];
    for (size_t i = 0; i < sizeof(initial) - 1; i++)
        initial[i] = i == ROPE_LEAF_MAX - 1 ? '\n' : 'a';
    size_t length = sizeof(initial) - 1;
    Rope *rope = make_rope(initial, length);
    assert(rope_insert(rope, ROPE_LEAF_MAX, "X", 1) == ROPE_OK);
    memmove(initial + ROPE_LEAF_MAX + 1, initial + ROPE_LEAF_MAX,
            length - ROPE_LEAF_MAX);
    initial[ROPE_LEAF_MAX] = 'X';
    length++;
    expect_text(rope, initial, length);
    assert(rope_insert(rope, length / 2, NULL, 0) == ROPE_OK);
    assert(rope_insert(rope, 0, "", 0) == ROPE_OK);
    expect_unchanged(rope, initial, length);
    rope_destroy(rope);

    insert_expect("ab", 2, 1, "\n", 1, "a\nb", 3);
    insert_expect("a\nb", 3, 1, "X", 1, "aX\nb", 4);
    insert_expect("a\nb", 3, 2, "X", 1, "a\nXb", 4);
    insert_expect("abcd", 4, 2, "one\ntwo\nthree", 13,
                  "abone\ntwo\nthreecd", 17);

    {
        char chunk[ROPE_LEAF_MAX * 2 + 3];
        for (size_t i = 0; i < sizeof(chunk) - 1; i++)
            chunk[i] = i % 31 == 30 ? '\n' : 'c';
        size_t chunk_length = sizeof(chunk) - 1;
        chunk[chunk_length] = '\0';
        rope = make_rope("", 0);
        assert(rope_insert(rope, 0, chunk, chunk_length) == ROPE_OK);
        expect_text(rope, chunk, chunk_length);
        rope_destroy(rope);
    }

    rope = make_rope("A\xc2\xa2Z", 4);
    assert(rope_insert(rope, 2, NULL, 0) == ROPE_ERR_UTF8);
    expect_unchanged(rope, "A\xc2\xa2Z", 4);
    assert(rope_insert(rope, 5, "x", 1) == ROPE_ERR_RANGE);
    assert(rope_insert(rope, (size_t)-5, "x", 1) == ROPE_ERR_RANGE);
    expect_unchanged(rope, "A\xc2\xa2Z", 4);
    rope_destroy(rope);

    {
        char large[ROPE_LEAF_MAX * 4 + 16];
        for (size_t i = 0; i < sizeof(large) - 1; i++)
            large[i] = i % 41 == 40 ? '\n' : 'q';
        size_t large_length = sizeof(large) - 1;
        size_t insertion_pos = ROPE_LEAF_MAX * 2;
        const char multiline[] = "multiline\nreplacement\ntext";
        char *expected = malloc(large_length + sizeof(multiline));
        assert(expected != NULL);
        memcpy(expected, large, insertion_pos);
        memcpy(expected + insertion_pos, multiline, sizeof(multiline) - 1);
        memcpy(expected + insertion_pos + sizeof(multiline) - 1,
               large + insertion_pos, large_length - insertion_pos);
        rope = make_rope(large, large_length);
        assert(rope_insert(rope, insertion_pos, multiline,
                           sizeof(multiline) - 1) == ROPE_OK);
        expect_text(rope, expected, large_length + sizeof(multiline) - 1);
        free(expected);
        rope_destroy(rope);
        rope = make_rope(large, large_length);
        assert(rope_insert(rope, 0, NULL, 0) == ROPE_OK);
        assert(rope_insert(rope, large_length, "", 0) == ROPE_OK);
        expect_text(rope, large, large_length);
        rope_destroy(rope);

        large[ROPE_LEAF_MAX] = '\n';
        large[ROPE_LEAF_MAX * 2] = '\n';
        rope = make_rope(large, large_length);
        size_t delete_start = 2;
        size_t delete_end = ROPE_LEAF_MAX * 3;
        assert(rope_delete(rope, delete_start, delete_end) == ROPE_OK);
        char *after_delete = malloc(large_length - (delete_end - delete_start) + 1);
        assert(after_delete != NULL);
        memcpy(after_delete, large, delete_start);
        memcpy(after_delete + delete_start, large + delete_end,
               large_length - delete_end);
        size_t after_length = large_length - (delete_end - delete_start);
        after_delete[after_length] = '\0';
        expect_text(rope, after_delete, after_length);
        rope_destroy(rope);
        free(after_delete);

        rope = make_rope(large, large_length);
        assert(rope_replace(rope, 0, 1, "first", 5) == ROPE_OK);
        assert(rope_replace(rope, ROPE_LEAF_MAX, ROPE_LEAF_MAX + 1,
                            "middle\nline", 11) == ROPE_OK);
        size_t final_length = 0;
        assert(rope_length(rope, &final_length) == ROPE_OK);
        assert(rope_replace(rope, final_length - 1, final_length,
                            "last", 4) == ROPE_OK);
        assert(rope_length(rope, &final_length) == ROPE_OK);
        assert(final_length == large_length + 5 - 1 + 11 - 1 + 4 - 1);
        assert(rope_test_check_invariants(rope));
        rope_destroy(rope);
    }

    {
        char crlf[ROPE_LEAF_MAX * 2 + 1];
        memset(crlf, 'r', sizeof(crlf) - 1);
        crlf[ROPE_LEAF_MAX - 1] = '\r';
        crlf[ROPE_LEAF_MAX] = '\n';
        crlf[sizeof(crlf) - 1] = '\0';
        rope = make_rope(crlf, sizeof(crlf) - 1);
        assert(rope_replace(rope, ROPE_LEAF_MAX - 1, ROPE_LEAF_MAX + 1,
                            "\nline\n", 6) == ROPE_OK);
        assert(rope_test_check_invariants(rope));
        rope_destroy(rope);
    }
}

static void test_seeded_default_set(void)
{
    static const uint64_t seeds[] = {
        UINT64_C(1), UINT64_C(0x123456789abcdef0),
        UINT64_C(0x9e3779b97f4a7c15), UINT64_C(0xdeadbeef),
        UINT64_C(0xffffffffffffffff)
    };
    for (size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++) {
        fprintf(stderr, "rope randomized seed=%llu\n",
                (unsigned long long)seeds[i]);
        test_seeded_random(seeds[i]);
    }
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

int main(int argc, char **argv)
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
    test_lifecycle_and_extract_contract();
    test_insert_and_multiline_contract();
    if (argc == 3 && strcmp(argv[1], "--seed") == 0) {
        char *end = NULL;
        unsigned long long parsed = strtoull(argv[2], &end, 0);
        if (end == argv[2] || *end != '\0') {
            fprintf(stderr, "invalid rope test seed: %s\n", argv[2]);
            return 2;
        }
        fprintf(stderr, "rope randomized seed=%llu\n", parsed);
        test_seeded_random((uint64_t)parsed);
    } else if (argc == 1) {
        test_seeded_default_set();
    } else {
        fprintf(stderr, "usage: %s [--seed <u64>]\n", argv[0]);
        return 2;
    }
    puts("rope tests passed");
    return 0;
}
