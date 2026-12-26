#ifndef CLEMENTINE_ROPE_H
#define CLEMENTINE_ROPE_H

#include <stddef.h>
#include <stdint.h>

/* Rope storage is opaque; callers may only use the public operations below. */
typedef struct Rope Rope;

typedef enum {
    ROPE_OK = 0,
    ROPE_ERR_ARGUMENT,
    ROPE_ERR_RANGE,
    ROPE_ERR_UTF8,
    ROPE_ERR_NUL,
    ROPE_ERR_LIMIT,
    ROPE_ERR_ALLOC
} RopeResult;

/*
 * Maximum document bytes. The bound reserves room for a NUL-terminated
 * extraction buffer and keeps its object size representable by ptrdiff_t.
 */
#define ROPE_MAX_BYTES \
    ((size_t)(((PTRDIFF_MAX - 1) < (SIZE_MAX - 1)) \
                  ? (PTRDIFF_MAX - 1) \
                  : (SIZE_MAX - 1)))

/*
 * Creates an empty Rope.
 * Ownership: on success, *out_rope is owned by the caller and must be passed
 * to rope_destroy(). The output is set to NULL on failure.
 * Returns ROPE_ERR_ARGUMENT for a NULL output and ROPE_ERR_ALLOC on OOM.
 */
RopeResult rope_create(Rope **out_rope);

/*
 * Creates a Rope by copying text_length bytes from text.
 * Ownership: text is borrowed only for this call. On success, *out_rope is
 * caller-owned and must be passed to rope_destroy(); it is NULL on failure.
 * text may be NULL only when text_length is zero. Embedded NUL and malformed
 * UTF-8 are rejected. The copied text is not required to be NUL-terminated.
 */
RopeResult rope_from_text(const char *text, size_t text_length,
                          Rope **out_rope);

/*
 * Destroys a Rope and releases its internal memory. NULL is a no-op.
 * A non-NULL pointer must refer to a live Rope; clear caller copies after use.
 */
void rope_destroy(Rope *rope);

/*
 * Reports the number of UTF-8 bytes stored in rope.
 * Ownership: out_length is caller-owned writable storage and is required.
 * It is set to zero on error. NULL rope or output returns ROPE_ERR_ARGUMENT.
 */
RopeResult rope_length(const Rope *rope, size_t *out_length);

/*
 * Inserts a copy of text at the UTF-8 byte position pos.
 * Ownership: text is borrowed only for this call and is never retained.
 * text may be NULL only when text_length is zero. Positions from zero through
 * rope_length(rope), inclusive, are allowed when on a code-point boundary.
 * On any error the Rope is unchanged.
 */
RopeResult rope_insert(Rope *rope, size_t pos,
                       const char *text, size_t text_length);

/*
 * Deletes the half-open UTF-8 byte range [start, end).
 * Both endpoints must be code-point boundaries. On any error the Rope is
 * unchanged. Deleting the entire document leaves a valid empty Rope.
 */
RopeResult rope_delete(Rope *rope, size_t start, size_t end);

/*
 * Replaces the half-open UTF-8 byte range [start, end) with a copy of text.
 * Ownership: text is borrowed only for this call and is never retained; it
 * may be NULL only when text_length is zero. On any error the Rope is
 * unchanged, including allocation failure.
 */
RopeResult rope_replace(Rope *rope, size_t start, size_t end,
                        const char *text, size_t text_length);

/*
 * Copies the half-open UTF-8 byte range [start, end) into a new allocation.
 * Ownership: out_text and out_length are required writable output pointers.
 * On success, *out_text belongs to the caller and must be released with
 * free(); it contains out_length text bytes plus a trailing NUL. An empty
 * range returns a valid one-byte allocation containing "\0" and length zero.
 * On error, available outputs are reset to NULL and zero.
 */
RopeResult rope_extract(const Rope *rope, size_t start, size_t end,
                        char **out_text, size_t *out_length);

#endif
