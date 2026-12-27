#include "engine.h"
#include "text_position.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rope_test_fail_at(size_t allocation_number);

static Document *from(const char *text)
{
    Document *doc = NULL;
    assert(document_from_text(text, strlen(text), &doc) == ENGINE_OK);
    assert(doc != NULL);
    return doc;
}

static EditOperation operation(EditOpKind kind, size_t start, size_t end,
                               const char *payload, size_t length,
                               uint64_t revision)
{
    EditOperation op = {0};
    op.kind = kind;
    op.start = start;
    op.end = end;
    op.payload = payload;
    op.payload_length = length;
    op.base_revision = revision;
    op.client_id = 12;
    op.request_id = 34;
    return op;
}

static void expect_text(Document *doc, const char *expected)
{
    char *actual = NULL;
    size_t length = 0;
    assert(document_serialize(doc, &actual, &length) == ENGINE_OK);
    assert(length == strlen(expected));
    assert(memcmp(actual, expected, length) == 0);
    assert(actual[length] == '\0');
    free(actual);
}

static void apply_ok(Document *doc, EditOperation *op, int changed,
                     uint64_t expected_revision)
{
    EditResult result;
    EngineResult status = engine_apply(doc, op, &result);
    if (status != ENGINE_OK)
        fprintf(stderr, "apply failed kind=%d start=%zu end=%zu len=%zu status=%d\n",
                (int)op->kind, op->start, op->end, op->payload_length, (int)status);
    assert(status == ENGINE_OK);
    assert(result.status == ENGINE_OK);
    assert(result.changed == changed);
    assert(result.new_revision == expected_revision);
    assert(result.accepted.changed == changed);
    assert(result.accepted.new_revision == expected_revision);
}

static void expect_error_unchanged(Document *doc, EditOperation *op,
                                   EngineResult expected, const char *text,
                                   uint64_t revision)
{
    EditResult result;
    EngineResult status = engine_apply(doc, op, &result);
    if (status != expected)
        fprintf(stderr, "unexpected error kind=%d start=%zu end=%zu len=%zu base=%llu got=%d expected=%d\n",
                (int)op->kind, op->start, op->end, op->payload_length,
                (unsigned long long)op->base_revision, (int)status, (int)expected);
    assert(status == expected);
    assert(result.status == expected);
    assert(result.new_revision == revision);
    expect_text(doc, text);
    uint64_t actual_revision = 99;
    assert(document_revision(doc, &actual_revision) == ENGINE_OK);
    assert(actual_revision == revision);
}

static void test_lifecycle(void)
{
    Document *doc = NULL;
    assert(document_create(&doc) == ENGINE_OK && doc != NULL);
    size_t length = 9;
    uint64_t revision = 9;
    assert(document_length(doc, &length) == ENGINE_OK && length == 0);
    assert(document_revision(doc, &revision) == ENGINE_OK && revision == 0);
    char *text = NULL;
    assert(document_serialize(doc, &text, &length) == ENGINE_OK);
    assert(text != NULL && text[0] == '\0' && length == 0);
    free(text);
    assert(document_extract(doc, 0, 0, &text, &length) == ENGINE_OK);
    assert(text != NULL && length == 0 && text[0] == '\0');
    free(text);
    Document *partial = from("abc");
    assert(document_extract(partial, 1, 2, &text, &length) == ENGINE_OK);
    assert(length == 1 && strcmp(text, "b") == 0);
    free(text);
    document_destroy(partial);
    document_destroy(NULL);
    document_destroy(doc);

    doc = NULL;
    assert(document_from_text(NULL, 0, &doc) == ENGINE_OK && doc != NULL);
    document_destroy(doc);
    doc = NULL;
    assert(document_from_text("", 0, &doc) == ENGINE_OK && doc != NULL);
    document_destroy(doc);
    doc = (Document *)(uintptr_t)1;
    assert(document_from_text(NULL, 1, &doc) == ENGINE_ERR_ARGUMENT && doc == NULL);
    doc = (Document *)(uintptr_t)1;
    assert(document_from_text("\xc0\x80", 2, &doc) == ENGINE_ERR_UTF8 && doc == NULL);
    const char nul_text[] = {'a', '\0', 'b'};
    assert(document_from_text(nul_text, sizeof(nul_text), &doc) == ENGINE_ERR_NUL);

    length = 8;
    assert(document_length(NULL, &length) == ENGINE_ERR_ARGUMENT && length == 0);
    revision = 8;
    assert(document_revision(NULL, &revision) == ENGINE_ERR_ARGUMENT && revision == 0);
    text = (char *)(uintptr_t)1;
    length = 8;
    assert(document_extract(NULL, 0, 0, &text, &length) == ENGINE_ERR_ARGUMENT);
    assert(text == NULL && length == 0);
    assert(document_serialize(NULL, &text, &length) == ENGINE_ERR_ARGUMENT);
    assert(text == NULL && length == 0);
}

static void test_sequence_and_ownership(void)
{
    Document *doc = from("hello");
    char *payload = malloc(7);
    assert(payload != NULL);
    memcpy(payload, " world", 7);
    EditOperation op = operation(EDIT_OP_INSERT, 5, 5, payload, 6, 0);
    EditResult result;
    assert(engine_apply(doc, &op, &result) == ENGINE_OK);
    memset(payload, 'X', 6);
    free(payload);
    expect_text(doc, "hello world");
    assert(result.new_revision == 1 && result.accepted.payload_length == 6);

    op = operation(EDIT_OP_DELETE, 5, 11, NULL, 0, 1);
    apply_ok(doc, &op, 1, 2);
    expect_text(doc, "hello");
    op = operation(EDIT_OP_REPLACE, 1, 4, "i", 1, 2);
    apply_ok(doc, &op, 1, 3);
    expect_text(doc, "hio");

    op = operation(EDIT_OP_INSERT, 3, 3, NULL, 0, 3);
    apply_ok(doc, &op, 0, 3);
    op = operation(EDIT_OP_DELETE, 1, 1, "", 0, 3);
    apply_ok(doc, &op, 0, 3);
    op = operation(EDIT_OP_REPLACE, 0, 3, "", 0, 3);
    apply_ok(doc, &op, 1, 4);
    expect_text(doc, "");
    op = operation(EDIT_OP_INSERT, 0, 0, NULL, 0, 4);
    apply_ok(doc, &op, 0, 4);
    op = operation(EDIT_OP_INSERT, 0, 0, "again", 5, 4);
    apply_ok(doc, &op, 1, 5);
    expect_text(doc, "again");

    char *copied = NULL;
    size_t copied_length = 0;
    assert(document_extract(doc, 0, 5, &copied, &copied_length) == ENGINE_OK);
    op = operation(EDIT_OP_REPLACE, 0, 5, copied, copied_length, 5);
    apply_ok(doc, &op, 1, 6);
    free(copied);
    expect_text(doc, "again");
    document_destroy(doc);
}

static void test_multiline_and_invalid_requests(void)
{
    Document *doc = from("a\r\nb");
    EditOperation op = operation(EDIT_OP_INSERT, 4, 4, "\n\nλ🙂e\xcc\x81", 11, 0);
    apply_ok(doc, &op, 1, 1);
    expect_text(doc, "a\r\nb\n\nλ🙂e\xcc\x81");
    op = operation(EDIT_OP_REPLACE, 1, 2, "", 0, 1); /* split CRLF is allowed */
    apply_ok(doc, &op, 1, 2);
    expect_text(doc, "a\nb\n\nλ🙂e\xcc\x81");
    op = operation(EDIT_OP_INSERT, 0, 0, "\nX\n", 3, 2);
    apply_ok(doc, &op, 1, 3);
    expect_text(doc, "\nX\na\nb\n\nλ🙂e\xcc\x81");

    const char *stable = "\nX\na\nb\n\nλ🙂e\xcc\x81";
    size_t stable_length = strlen(stable);
    op = operation((EditOpKind)99, 0, 0, NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_INVALID_OP, stable, 3);
    op = operation((EditOpKind)-1, 0, 0, NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_INVALID_OP, stable, 3);
    op = operation(EDIT_OP_DELETE, 0, 1, "x", 1, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_INVALID_OP, stable, 3);
    op = operation(EDIT_OP_INSERT, 0, 1, "x", 1, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_INVALID_OP, stable, 3);
    op = operation(EDIT_OP_INSERT, 0, 0, NULL, 1, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_ARGUMENT, stable, 3);
    op = operation(EDIT_OP_DELETE, 0, 1, NULL, 0, 1);
    expect_error_unchanged(doc, &op, ENGINE_ERR_STALE_REVISION, stable, 3);
    op = operation(EDIT_OP_DELETE, SIZE_MAX, SIZE_MAX, NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_RANGE, stable, 3);
    op = operation(EDIT_OP_REPLACE, 3, 2, NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_RANGE, stable, 3);
    op = operation(EDIT_OP_REPLACE, stable_length, stable_length + 1,
                   NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_RANGE, stable, 3);

    const char invalid[] = {(char)0xc0, (char)0x80};
    op = operation(EDIT_OP_INSERT, 0, 0, invalid, sizeof(invalid), 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_UTF8, stable, 3);
    const char embedded_nul[] = {'\0', (char)0xff};
    op = operation(EDIT_OP_INSERT, 0, 0, embedded_nul, sizeof(embedded_nul), 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_NUL, stable, 3);
    op = operation(EDIT_OP_INSERT, 0, 0, "x", ENGINE_MAX_PAYLOAD_BYTES + 1, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_LIMIT, stable, 3);
    op = operation(EDIT_OP_INSERT, 0, 0, "x", SIZE_MAX, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_LIMIT, stable, 3);

    /* A byte inside the two-byte lambda is not an editable boundary. */
    size_t lambda = 8;
    op = operation(EDIT_OP_DELETE, lambda + 1, lambda + 1, NULL, 0, 3);
    expect_error_unchanged(doc, &op, ENGINE_ERR_UTF8, stable, 3);
    document_destroy(doc);
}

static void test_revision_and_oom(void)
{
    Document *doc = from("0123456789abcdef");
    char before[17];
    memcpy(before, "0123456789abcdef", sizeof(before));
    EditOperation op = operation(EDIT_OP_INSERT, 8, 8, "XYZ", 3, 0);
    int saw_oom = 0;
    int succeeded = 0;
    for (size_t failure = 1; failure < 64; failure++) {
        rope_test_fail_at(failure);
        EditResult result;
        EngineResult status = engine_apply(doc, &op, &result);
        rope_test_fail_at(0);
        if (status == ENGINE_OK) {
            assert(result.new_revision == 1);
            succeeded = 1;
            break;
        }
        assert(status == ENGINE_ERR_ALLOC);
        assert(result.new_revision == 0);
        expect_text(doc, before);
        saw_oom = 1;
    }
    assert(saw_oom && succeeded);
    expect_text(doc, "01234567XYZ89abcdef");

    op = operation(EDIT_OP_INSERT, 0, 0, "x", 1, 0);
    expect_error_unchanged(doc, &op, ENGINE_ERR_STALE_REVISION,
                           "01234567XYZ89abcdef", 1);
#ifdef CLEMENTINE_ENGINE_TEST_HOOKS
    engine_test_set_revision(doc, UINT64_MAX);
    op = operation(EDIT_OP_DELETE, 0, 1, NULL, 0, UINT64_MAX);
    expect_error_unchanged(doc, &op, ENGINE_ERR_REVISION_OVERFLOW,
                           "01234567XYZ89abcdef", UINT64_MAX);
#endif
    document_destroy(doc);

#ifdef CLEMENTINE_ENGINE_TEST_HOOKS
    Document *failed = (Document *)(uintptr_t)1;
    engine_test_fail_at(1);
    assert(document_create(&failed) == ENGINE_ERR_ALLOC && failed == NULL);
    engine_test_fail_at(1);
    assert(document_from_text("abc", 3, &failed) == ENGINE_ERR_ALLOC);
    assert(failed == NULL);
    engine_test_fail_at(0);
#endif
}

static void test_cursor_mapping(void)
{
    EditOperation op = operation(EDIT_OP_INSERT, 4, 4, "abc", 3, 0);
    size_t mapped = 99;
    assert(engine_map_cursor(&op, 10, 2, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 2);
    assert(engine_map_cursor(&op, 10, 4, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 4);
    assert(engine_map_cursor(&op, 10, 4, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 7);
    assert(engine_map_cursor(&op, 10, 8, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 11);

    op = operation(EDIT_OP_DELETE, 3, 7, NULL, 0, 0);
    assert(engine_map_cursor(&op, 10, 2, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 2);
    assert(engine_map_cursor(&op, 10, 3, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 3);
    assert(engine_map_cursor(&op, 10, 5, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 3);
    assert(engine_map_cursor(&op, 10, 7, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 3);
    assert(engine_map_cursor(&op, 10, 9, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 5);
    op = operation(EDIT_OP_DELETE, 0, 10, NULL, 0, 0);
    assert(engine_map_cursor(&op, 10, 10, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 0);

    op = operation(EDIT_OP_REPLACE, 3, 7, "XY", 2, 0);
    assert(engine_map_cursor(&op, 10, 2, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 2);
    assert(engine_map_cursor(&op, 10, 3, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 3);
    assert(engine_map_cursor(&op, 10, 5, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 3);
    assert(engine_map_cursor(&op, 10, 5, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 5);
    assert(engine_map_cursor(&op, 10, 7, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 5);
    assert(engine_map_cursor(&op, 10, 9, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 7);
    op = operation(EDIT_OP_REPLACE, 3, 7, "123456", 6, 0);
    assert(engine_map_cursor(&op, 10, 9, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 11);
    op = operation(EDIT_OP_REPLACE, 4, 4, "xy", 2, 0);
    assert(engine_map_cursor(&op, 10, 4, CURSOR_LEFT, &mapped) == ENGINE_OK && mapped == 4);
    assert(engine_map_cursor(&op, 10, 4, CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 6);

    op = operation(EDIT_OP_INSERT, 1, 1, "x", 1, 0);
    assert(engine_map_cursor(&op, 4, 5, CURSOR_LEFT, &mapped) == ENGINE_ERR_RANGE);
    op = operation(EDIT_OP_INSERT, SIZE_MAX, SIZE_MAX, "x", 1, 0);
    assert(engine_map_cursor(&op, SIZE_MAX, SIZE_MAX, CURSOR_RIGHT, &mapped) == ENGINE_ERR_RANGE);
    assert(engine_map_cursor(&op, SIZE_MAX, SIZE_MAX, (CursorAffinity)99,
                             &mapped) == ENGINE_ERR_ARGUMENT);

    const char unicode[] = "aλb";
    op = operation(EDIT_OP_INSERT, 3, 3, "é", 2, 0);
    assert(engine_map_cursor(&op, sizeof(unicode) - 1, 3,
                             CURSOR_RIGHT, &mapped) == ENGINE_OK && mapped == 5);
    size_t line = 99;
    size_t column = 99;
    const char edited[] = "aλéb";
    assert(text_position_from_offset_bytes(edited, sizeof(edited) - 1, mapped,
                                           &line, &column) == TEXT_POSITION_OK);
    assert(line == 0 && column == 5);
    assert(text_position_from_offset_codepoints(edited, sizeof(edited) - 1,
                                               mapped, &line, &column) ==
           TEXT_POSITION_OK);
    assert(line == 0 && column == 3);
}

int main(void)
{
    test_lifecycle();
    test_sequence_and_ownership();
    test_multiline_and_invalid_requests();
    test_revision_and_oom();
    test_cursor_mapping();
    puts("engine tests passed");
    return 0;
}
