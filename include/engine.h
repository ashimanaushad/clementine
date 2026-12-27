#ifndef CLEMENTINE_ENGINE_H
#define CLEMENTINE_ENGINE_H

#include <stddef.h>
#include <stdint.h>

/* The engine is the sole document mutation boundary and owns its Rope. */
typedef struct Document Document;

typedef enum {
    EDIT_OP_INVALID = 0,
    EDIT_OP_INSERT,
    EDIT_OP_DELETE,
    EDIT_OP_REPLACE
} EditOpKind;

typedef enum {
    ENGINE_OK = 0,
    ENGINE_ERR_ARGUMENT,
    ENGINE_ERR_INVALID_OP,
    ENGINE_ERR_STALE_REVISION,
    ENGINE_ERR_RANGE,
    ENGINE_ERR_UTF8,
    ENGINE_ERR_NUL,
    ENGINE_ERR_LIMIT,
    ENGINE_ERR_ALLOC,
    ENGINE_ERR_REVISION_OVERFLOW
} EngineResult;

#define ENGINE_MAX_PAYLOAD_BYTES ((size_t)1048576)

typedef struct {
    EditOpKind kind;
    size_t start;
    size_t end; /* half-open [start, end); INSERT requires start == end */
    const char *payload; /* borrowed for engine_apply() only; never retained */
    size_t payload_length;
    uint64_t client_id;
    uint64_t request_id;
    uint64_t base_revision; /* mandatory stale-edit precondition */
} EditOperation;

typedef struct {
    EditOpKind kind;
    size_t start;
    size_t end;
    size_t payload_length;
    uint64_t client_id;
    uint64_t request_id;
    uint64_t base_revision;
    uint64_t new_revision;
    int changed;
} AcceptedEdit; /* metadata only; contains no caller-owned payload pointer */

typedef struct {
    EngineResult status;
    uint64_t base_revision;
    uint64_t new_revision; /* current revision on failure */
    int changed;
    AcceptedEdit accepted; /* meaningful only when status == ENGINE_OK */
} EditResult;

/* On success, outputs are caller-owned; on error, available outputs are reset. */
EngineResult document_create(Document **out_doc);
EngineResult document_from_text(const char *text, size_t text_length,
                                Document **out_doc);
void document_destroy(Document *doc);
EngineResult document_length(const Document *doc, size_t *out_length);
EngineResult document_revision(const Document *doc, uint64_t *out_revision);
/* Extracted text is malloc-owned by the caller and must be freed. */
EngineResult document_extract(const Document *doc, size_t start, size_t end,
                              char **out_text, size_t *out_length);
EngineResult document_serialize(const Document *doc,
                                char **out_text, size_t *out_length);
/* Payload is borrowed only through this call; mutation failure is atomic. */
EngineResult engine_apply(Document *doc, const EditOperation *op,
                          EditResult *out_result);
/* Returned messages have static storage duration and must not be freed. */
const char *engine_error_message(EngineResult result);

typedef enum {
    CURSOR_LEFT = 0,
    CURSOR_RIGHT
} CursorAffinity;

/* Pure byte-offset mapping. Rejects invalid old cursors and arithmetic overflow. */
EngineResult engine_map_cursor(const EditOperation *op, size_t old_length,
                               size_t cursor, CursorAffinity affinity,
                               size_t *out_cursor);

#ifdef CLEMENTINE_ENGINE_TEST_HOOKS
void engine_test_fail_at(size_t allocation_number);
void engine_test_set_revision(Document *doc, uint64_t revision);
#endif

#endif
