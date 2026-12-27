#include "engine.h"

#include "rope.h"

#include <stdlib.h>

struct Document {
    Rope *rope;
    uint64_t revision;
};

#ifdef CLEMENTINE_ENGINE_TEST_HOOKS
static size_t engine_alloc_count;
static size_t engine_fail_at;

void engine_test_fail_at(size_t allocation_number)
{
    engine_alloc_count = 0;
    engine_fail_at = allocation_number;
}

static void *engine_malloc(size_t size)
{
    engine_alloc_count++;
    if (engine_fail_at != 0 && engine_alloc_count == engine_fail_at) return NULL;
    return malloc(size);
}

void engine_test_set_revision(Document *doc, uint64_t revision)
{
    if (doc != NULL) doc->revision = revision;
}
#else
#define engine_malloc malloc
#endif

static EngineResult map_rope_result(RopeResult result)
{
    switch (result) {
    case ROPE_OK: return ENGINE_OK;
    case ROPE_ERR_ARGUMENT: return ENGINE_ERR_ARGUMENT;
    case ROPE_ERR_RANGE: return ENGINE_ERR_RANGE;
    case ROPE_ERR_UTF8: return ENGINE_ERR_UTF8;
    case ROPE_ERR_NUL: return ENGINE_ERR_NUL;
    case ROPE_ERR_LIMIT: return ENGINE_ERR_LIMIT;
    case ROPE_ERR_ALLOC: return ENGINE_ERR_ALLOC;
    }
    return ENGINE_ERR_ARGUMENT;
}

static EngineResult make_document(Rope *rope, Document **out_doc)
{
    Document *doc = engine_malloc(sizeof(*doc));
    if (doc == NULL) {
        rope_destroy(rope);
        return ENGINE_ERR_ALLOC;
    }
    doc->rope = rope;
    doc->revision = 0;
    *out_doc = doc;
    return ENGINE_OK;
}

EngineResult document_create(Document **out_doc)
{
    if (out_doc != NULL) *out_doc = NULL;
    if (out_doc == NULL) return ENGINE_ERR_ARGUMENT;
    Rope *rope = NULL;
    EngineResult result = map_rope_result(rope_create(&rope));
    if (result != ENGINE_OK) return result;
    return make_document(rope, out_doc);
}

EngineResult document_from_text(const char *text, size_t text_length,
                                Document **out_doc)
{
    if (out_doc != NULL) *out_doc = NULL;
    if (out_doc == NULL) return ENGINE_ERR_ARGUMENT;
    Rope *rope = NULL;
    EngineResult result = map_rope_result(rope_from_text(text, text_length, &rope));
    if (result != ENGINE_OK) return result;
    return make_document(rope, out_doc);
}

void document_destroy(Document *doc)
{
    if (doc != NULL) {
        rope_destroy(doc->rope);
        free(doc);
    }
}

EngineResult document_length(const Document *doc, size_t *out_length)
{
    if (out_length != NULL) *out_length = 0;
    if (doc == NULL || out_length == NULL) return ENGINE_ERR_ARGUMENT;
    return map_rope_result(rope_length(doc->rope, out_length));
}

EngineResult document_revision(const Document *doc, uint64_t *out_revision)
{
    if (out_revision != NULL) *out_revision = 0;
    if (doc == NULL || out_revision == NULL) return ENGINE_ERR_ARGUMENT;
    *out_revision = doc->revision;
    return ENGINE_OK;
}

EngineResult document_extract(const Document *doc, size_t start, size_t end,
                              char **out_text, size_t *out_length)
{
    if (out_text != NULL) *out_text = NULL;
    if (out_length != NULL) *out_length = 0;
    if (doc == NULL || out_text == NULL || out_length == NULL)
        return ENGINE_ERR_ARGUMENT;
    return map_rope_result(rope_extract(doc->rope, start, end, out_text, out_length));
}

EngineResult document_serialize(const Document *doc,
                                char **out_text, size_t *out_length)
{
    size_t length = 0;
    EngineResult result = document_length(doc, &length);
    if (out_text != NULL) *out_text = NULL;
    if (out_length != NULL) *out_length = 0;
    if (result != ENGINE_OK) return result;
    return document_extract(doc, 0, length, out_text, out_length);
}

static void reset_edit_result(EditResult *out_result, const Document *doc,
                              uint64_t base_revision)
{
    *out_result = (EditResult){0};
    out_result->status = ENGINE_ERR_ARGUMENT;
    out_result->base_revision = base_revision;
    if (doc != NULL) out_result->new_revision = doc->revision;
}

EngineResult engine_apply(Document *doc, const EditOperation *op,
                          EditResult *out_result)
{
    if (out_result != NULL) reset_edit_result(out_result, doc,
                                               op == NULL ? 0 : op->base_revision);
    if (doc == NULL || op == NULL || out_result == NULL) return ENGINE_ERR_ARGUMENT;

    EngineResult result = ENGINE_OK;
    if (op->kind != EDIT_OP_INSERT && op->kind != EDIT_OP_DELETE &&
        op->kind != EDIT_OP_REPLACE) {
        result = ENGINE_ERR_INVALID_OP;
    } else if (op->payload == NULL && op->payload_length != 0) {
        result = ENGINE_ERR_ARGUMENT;
    } else if ((op->kind == EDIT_OP_INSERT && op->start != op->end) ||
               (op->kind == EDIT_OP_DELETE && op->payload_length != 0)) {
        result = ENGINE_ERR_INVALID_OP;
    } else if (op->base_revision != doc->revision) {
        result = ENGINE_ERR_STALE_REVISION;
    }

    size_t old_length = 0;
    if (result == ENGINE_OK) result = map_rope_result(rope_length(doc->rope, &old_length));
    if (result == ENGINE_OK && (op->start > op->end || op->end > old_length))
        result = ENGINE_ERR_RANGE;
    if (result == ENGINE_OK && op->payload_length > ENGINE_MAX_PAYLOAD_BYTES)
        result = ENGINE_ERR_LIMIT;
    if (result == ENGINE_OK && op->kind == EDIT_OP_INSERT &&
        (old_length > ROPE_MAX_BYTES ||
         op->payload_length > ROPE_MAX_BYTES - old_length))
        result = ENGINE_ERR_LIMIT;
    if (result == ENGINE_OK && op->kind == EDIT_OP_REPLACE) {
        size_t removed = op->end - op->start;
        size_t retained = old_length - removed;
        if (retained > ROPE_MAX_BYTES ||
            op->payload_length > ROPE_MAX_BYTES - retained)
            result = ENGINE_ERR_LIMIT;
    }

    int changed = 0;
    if (result == ENGINE_OK) {
        changed = op->kind == EDIT_OP_INSERT ? op->payload_length != 0 :
                  op->kind == EDIT_OP_DELETE ? op->start != op->end :
                  op->start != op->end || op->payload_length != 0;
        if (changed && doc->revision == UINT64_MAX)
            result = ENGINE_ERR_REVISION_OVERFLOW;
    }

    if (result == ENGINE_OK && changed) {
        RopeResult rope_result;
        if (op->kind == EDIT_OP_INSERT)
            rope_result = rope_insert(doc->rope, op->start,
                                      op->payload, op->payload_length);
        else if (op->kind == EDIT_OP_DELETE)
            rope_result = rope_delete(doc->rope, op->start, op->end);
        else
            rope_result = rope_replace(doc->rope, op->start, op->end,
                                       op->payload, op->payload_length);
        result = map_rope_result(rope_result);
        if (result == ENGINE_OK) doc->revision++;
    } else if (result == ENGINE_OK && op->kind != EDIT_OP_INSERT) {
        /* Rope still validates range boundaries for zero-length edits. */
        RopeResult rope_result = op->kind == EDIT_OP_DELETE ?
            rope_delete(doc->rope, op->start, op->end) :
            rope_replace(doc->rope, op->start, op->end,
                         op->payload, op->payload_length);
        result = map_rope_result(rope_result);
    } else if (result == ENGINE_OK) {
        /* Zero-byte insert must still validate its position boundary. */
        result = map_rope_result(rope_insert(doc->rope, op->start, NULL, 0));
    }

    out_result->status = result;
    out_result->new_revision = doc->revision;
    if (result == ENGINE_OK) {
        out_result->changed = changed;
        out_result->accepted = (AcceptedEdit){
            .kind = op->kind, .start = op->start, .end = op->end,
            .payload_length = op->payload_length, .client_id = op->client_id,
            .request_id = op->request_id, .base_revision = op->base_revision,
            .new_revision = doc->revision, .changed = changed
        };
    }
    return result;
}

const char *engine_error_message(EngineResult result)
{
    switch (result) {
    case ENGINE_OK: return "success";
    case ENGINE_ERR_ARGUMENT: return "invalid argument";
    case ENGINE_ERR_INVALID_OP: return "invalid edit operation";
    case ENGINE_ERR_STALE_REVISION: return "stale document revision";
    case ENGINE_ERR_RANGE: return "edit range is outside the document";
    case ENGINE_ERR_UTF8: return "invalid UTF-8 or code-point boundary";
    case ENGINE_ERR_NUL: return "embedded NUL byte is not allowed";
    case ENGINE_ERR_LIMIT: return "operation or document size limit exceeded";
    case ENGINE_ERR_ALLOC: return "allocation failed";
    case ENGINE_ERR_REVISION_OVERFLOW: return "document revision overflow";
    }
    return "unknown engine error";
}

EngineResult engine_map_cursor(const EditOperation *op, size_t old_length,
                               size_t cursor, CursorAffinity affinity,
                               size_t *out_cursor)
{
    if (out_cursor != NULL) *out_cursor = 0;
    if (op == NULL || out_cursor == NULL ||
        (affinity != CURSOR_LEFT && affinity != CURSOR_RIGHT))
        return ENGINE_ERR_ARGUMENT;
    if (cursor > old_length || op->start > op->end || op->end > old_length)
        return ENGINE_ERR_RANGE;
    if (op->kind != EDIT_OP_INSERT && op->kind != EDIT_OP_DELETE &&
        op->kind != EDIT_OP_REPLACE) return ENGINE_ERR_INVALID_OP;
    if (op->kind == EDIT_OP_INSERT && op->start != op->end)
        return ENGINE_ERR_INVALID_OP;
    if ((op->kind == EDIT_OP_DELETE && op->payload_length != 0) ||
        op->payload_length > ENGINE_MAX_PAYLOAD_BYTES)
        return ENGINE_ERR_INVALID_OP;

    size_t mapped = cursor;
    size_t start = op->start;
    size_t end = op->end;
    size_t inserted = op->kind == EDIT_OP_DELETE ? 0 : op->payload_length;
    size_t removed = op->kind == EDIT_OP_INSERT ? 0 : end - start;
    if (op->kind == EDIT_OP_INSERT || start == end) {
        if (cursor > start || (cursor == start && affinity == CURSOR_RIGHT)) {
            if (inserted > SIZE_MAX - cursor) return ENGINE_ERR_RANGE;
            mapped = cursor + inserted;
        }
    } else if (op->kind == EDIT_OP_DELETE) {
        if (cursor >= end) mapped = cursor - removed;
        else if (cursor > start) mapped = start;
    } else if (cursor < start) {
        mapped = cursor;
    } else if (cursor == start) {
        mapped = start;
    } else if (cursor < end) {
        mapped = affinity == CURSOR_LEFT ? start : start + inserted;
    } else {
        size_t retained_cursor = cursor - removed;
        if (inserted > SIZE_MAX - retained_cursor) return ENGINE_ERR_RANGE;
        mapped = retained_cursor + inserted;
    }
    *out_cursor = mapped;
    return ENGINE_OK;
}
