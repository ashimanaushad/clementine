# Rope P3.1 Contract Test Expectations

This document defines expected public behavior for a future Rope implementation. P3.1 adds these expectations but does not add an implementation or executable tests. Each mutating error case must also verify that the Rope's bytes and length remain unchanged.

## Empty Rope and basic ranges

- `rope_create()` and `rope_from_text(NULL, 0)` / `rope_from_text("", 0)` create equivalent empty Ropes with length zero.
- On an empty Rope, `rope_insert(0, text, length)` succeeds; inserting at position 1 returns `ROPE_ERR_RANGE`.
- Deleting `[0, 0)` succeeds unchanged; deleting `[0, 1)` returns `ROPE_ERR_RANGE`.
- Replacing `[0, 0)` with empty input succeeds unchanged; replacing it with non-empty valid text inserts that text.
- Extracting `[0, 0)` succeeds with an allocated buffer containing `"\0"` and output length zero.
- For a non-empty Rope, positions 0 and length are valid. Position length + 1 is invalid.
- `start == end == length` is a valid empty range. `[0, length)` deletes, replaces, or extracts the whole document.
- `start > end`, `end > length`, and `start > length` return `ROPE_ERR_RANGE`.

## Empty edits, nulls, and outputs

- Inserting `(NULL, 0)` at a valid position succeeds unchanged. Inserting `(NULL, 0)` at a position inside a multi-byte code point returns `ROPE_ERR_UTF8`.
- Deleting `[k, k)` succeeds unchanged when `k` is a valid code-point boundary.
- Replacing `[s, e)` with `(NULL, 0)` has the effect of deleting that range.
- Replacing `[k, k)` with valid text has the effect of insertion.
- A NULL text pointer with positive length returns `ROPE_ERR_ARGUMENT`; no zero-count `memcpy()` is made with a NULL source.
- NULL Rope inputs to length/edit/extract operations return `ROPE_ERR_ARGUMENT`. `rope_destroy(NULL)` is a no-op. A dangling pointer after destruction is outside the API contract and cannot be validated safely.
- If a non-NULL output pointer is supplied, `rope_length()` sets its output to zero on error. `rope_extract()` sets available outputs to NULL and zero on error. Required output pointers that are NULL return `ROPE_ERR_ARGUMENT`.
- Destroying the Rope is the caller's responsibility. Extracted buffers are released with `free()`.

## UTF-8, NUL, and line endings

- Valid one-, two-, three-, and four-byte code points can be constructed, inserted, replaced, deleted, and extracted when endpoints are code-point boundaries.
- For every multi-byte code point, attempt insert, delete, replace, and extract at each interior byte position; each returns `ROPE_ERR_UTF8` without changing the Rope.
- Reject invalid lead bytes, invalid/missing continuation bytes, overlong encodings, UTF-16 surrogate values, values greater than U+10FFFF, and truncated trailing sequences with `ROPE_ERR_UTF8`.
- Reject an embedded `0x00` within the explicit input length with `ROPE_ERR_NUL`. A terminator after the explicit length is not part of the input.
- Leading newline, trailing newline, and consecutive `\n\n` bytes are preserved and counted normally.
- Preserve `\r\n` as two bytes. Ranges that split between `\r` and `\n` extract the selected single byte correctly.
- Very large single-line documents have no special line limit in the Rope contract beyond `ROPE_MAX_BYTES` and available memory.

## Limits, arithmetic, and failure atomicity

- `rope_from_text()` with length greater than `ROPE_MAX_BYTES` returns `ROPE_ERR_LIMIT`.
- Insert and replace return `ROPE_ERR_LIMIT` when the computed final length exceeds the configured maximum.
- For replacement, compute `retained = old_length - (end - start)` before checking whether `text_length <= ROPE_MAX_BYTES - retained`. When old length equals the maximum and replacement output remains within the maximum, the operation must not fail due to a premature `old_length + text_length` check.
- Test positions and lengths near `SIZE_MAX`, including `pos == SIZE_MAX`, `start == 5, end == SIZE_MAX`, and lengths that would wrap `old_length + text_length`. They must return a defined range/limit error without overflow or out-of-bounds access.
- Force allocation failure at every future allocation site in create, from-text, insert, delete, replace, and extract. Every failed mutator leaves original bytes and length unchanged. Extraction failure leaks no partial output and leaves output values NULL/zero.
- Replacing must be atomic; deleting first and then allowing insertion to fail is a contract failure.

## Future integration checks

- Compile a translation unit that includes only `rope.h` with C11, `-Wall -Wextra -Wpedantic -Werror`, and the repository POSIX feature flag.
- A future Rope-only test target must compile the nested `src/rope/rope.c` explicitly because the current `src/*.c` Makefile glob is not recursive. It must not link `-lncursesw`.
- Future UI integration must account for the current 4096-byte fixed buffer, C-string rendering calls, and `int` ncurses coordinates. Rope byte offsets do not finalize the cursor column unit.
- Run future allocation tests under AddressSanitizer/UndefinedBehaviorSanitizer with leak detection enabled; sanitizer results only cover executed test paths.
