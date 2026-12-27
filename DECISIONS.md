# Clementine – Architecture Decisions

## 1. Text Indexing
- Rope offsets and lengths count UTF-8 bytes. Valid positions are `[0, rope_length(rope)]`.
- Edit and extraction ranges are half-open: `[start, end)`, with `0 <= start <= end <= rope_length(rope)`.
- Every position and range endpoint must lie on a UTF-8 code-point boundary. Rope input is fully validated as UTF-8; malformed, overlong, surrogate, out-of-range, and truncated encodings are rejected.
- Grapheme clusters and display-cell widths are outside the Rope indexing contract. A combining mark may have its own byte range.
- Store newline (`\n`, `0x0A`) as a normal byte. It counts in length and offsets; there is no implicit trailing newline or sentinel.
- Preserve carriage return (`\r`) and CRLF as input bytes. `\r\n` is two bytes and may be split between the two ASCII characters. UI Enter-key normalization is separate.
- Embedded NUL bytes within the explicit input length are rejected. A terminating NUL outside that length is not Rope content.

## 2. Memory Ownership
- Rope owns and manages its internal memory.
- Input pointers are borrowed for the call and copied into Rope-owned storage; Rope does not retain caller buffers. A previously extracted caller-owned buffer may be used as input while it remains alive.
- Text APIs take explicit byte lengths. `text == NULL` is accepted only with length zero; zero-length inputs are never passed to `memcpy()`.
- `rope_extract()` returns a caller-owned allocation of `extract_length + 1` bytes. It appends a NUL terminator, reports the valid text byte length separately, and must be released with `free()`.
- Extracting an empty range returns a valid one-byte allocation containing `"\0"` and reports length zero.
- Mutating operations leave the Rope byte-for-byte unchanged on every validation, UTF-8, limit, or allocation failure. Replacement is atomic; it is not implemented as a committed delete followed by a possibly failing insert.
- `rope_destroy(NULL)` is a no-op. The caller must not use a Rope pointer after destruction and is responsible for clearing its own pointer.
- The canonical empty Rope has byte length zero and no zero-length dangling leaves. Creation, empty construction, and full deletion produce this state.
- `ROPE_MAX_BYTES` is `min(PTRDIFF_MAX - 1, SIZE_MAX - 1)`, ensuring an extracted result can reserve one additional terminator byte. Allocation may fail below this ceiling.

## 3. Rope API

### P3.1 proposed signature update

The signatures below replace the original P1.2 `0`/`-1` and pointer-return error convention. This update is proposed because those signatures cannot distinguish invalid input, range errors, configured-limit errors, and allocation failure. P3.1 uses a module-local `RopeResult`; no shared error header is introduced.

```c
#include <stddef.h>
#include <stdint.h>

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

#define ROPE_MAX_BYTES \\
    ((size_t)(((PTRDIFF_MAX - 1) < (SIZE_MAX - 1)) \\
                  ? (PTRDIFF_MAX - 1) \\
                  : (SIZE_MAX - 1)))

RopeResult rope_create(Rope **out_rope);
RopeResult rope_from_text(const char *text, size_t text_length,
                          Rope **out_rope);
void rope_destroy(Rope *rope);
RopeResult rope_length(const Rope *rope, size_t *out_length);
RopeResult rope_insert(Rope *rope, size_t pos,
                       const char *text, size_t text_length);
RopeResult rope_delete(Rope *rope, size_t start, size_t end);
RopeResult rope_replace(Rope *rope, size_t start, size_t end,
                        const char *text, size_t text_length);
RopeResult rope_extract(const Rope *rope, size_t start, size_t end,
                        char **out_text, size_t *out_length);
```

`out_rope`, `out_length`, and both extraction output pointers are required. When an output pointer is non-NULL, initialize it to NULL or zero before returning any error. `rope_length(NULL, ...)` returns `ROPE_ERR_ARGUMENT`, avoiding ambiguity with a valid empty Rope. `rope_destroy(NULL)` is safe; a dangling non-NULL pointer cannot be detected.

`ROPE_ERR_ARGUMENT` covers NULL required objects/outputs and NULL text paired with positive length. `ROPE_ERR_RANGE` covers unordered or out-of-range numeric positions. `ROPE_ERR_UTF8` covers malformed input or endpoints inside a code point. `ROPE_ERR_NUL` covers embedded NUL input. `ROPE_ERR_LIMIT` covers `ROPE_MAX_BYTES` and checked-arithmetic limits. `ROPE_ERR_ALLOC` covers allocation failure.

For insert, check `text_length <= ROPE_MAX_BYTES - old_length` after confirming the old length is within the maximum. For replace, validate the range, compute `retained_length = old_length - (end - start)`, then check `text_length <= ROPE_MAX_BYTES - retained_length`. Never check `old_length + text_length` before subtracting removed bytes. Check extraction's terminator addition before allocation.

`rope_copy()` into caller-provided storage is deferred; `rope_extract()` is the P3.1 copying API. No balancing or node-splitting complexity is promised by this interface. `rope_length()` is expected to be O(1) using stored length metadata; extraction takes at least O(extracted bytes).

## 3.1 P1.2 API safety rules

- The current UI API uses the module-local `UiResult` result enum. Reusable modules return errors to their callers and do not terminate the process. The application entry point chooses the process exit status after cleanup.
- Public pointer contracts state whether inputs are borrowed, copied, retained, or transferred; returned allocated buffers belong to the caller and state their valid length and cleanup action.
- Future text/byte APIs include explicit input lengths and output lengths. Keep capacity separate from length and check size arithmetic before allocation or indexing.
- P3.1 resolves the NUL policy, error categories, limits, and failure atomicity. API implementation, tree structure, deterministic allocator-failure tests, and UI integration remain later P3.x work.
- A shared error header is not required by the current UI. Add a small shared result definition only if multiple implemented modules need the same caller-visible error categories.

## 4. Terminal UI
- Use the ncurses library.

## 5. Git Workflow
- `main`: stable code.
- `person1-rope-engine`: Person 1 development branch.
- `person2-tui`: Person 2 development branch.
- Merge completed work into `main` through Pull Requests.

## 6. Communication
- Use Unix Domain Sockets for local client-session communication.
- Session Process owns the authoritative document.

## 7. IPC Protocol Format
- Use a binary message format.
- Use a 4-byte length prefix.
- Include protocol version and message type.
- Maximum message body size: 1 MiB.
- Do not transmit raw C structs.
- Encode payload fields explicitly.

## 8. Client IDs
- Session Process assigns a unique ID to every connected client.
- IDs are unique within a session.
- Remove disconnected clients from the active client list.
- Include client ID in cursor updates.

## 9. Cursor Position
- Represent cursor position using line and column.
- Both values are zero-based.
- Rope edit offsets are UTF-8 byte offsets; this does not finalize the cursor column unit.
- Every cursor update includes the sender's client ID.
- Exact column unit must be finalized before implementation.

## 10. Session Process Architecture
- Use a single-threaded event loop initially.
- Handle client connections and edit requests sequentially.
- Session Process owns the authoritative document.
- Broadcast accepted edits to connected clients.

## 11. Stale Edit Protection
- Every document change increments a revision number.
- Every edit request includes the revision the client is working from.
- Reject requests with outdated revisions.
- Tell the client to resynchronize with the latest revision.

## 12. Session Discovery
- Initial socket path: `/tmp/clementine.sock`.
- Session Process creates the socket on startup.
- Restrict socket permissions to the owner (`0600`).
- Remove the socket during normal shutdown.

## 13. P5.1 Modal Keymap
- The finalized minimal keymap and terminal/encoding edge cases are specified in `docs/KEYMAP.md`.
- Keyboard input is normalized to library-agnostic events and translated to typed modal intents. The keymap does not depend on ncurses and does not mutate the document.
- P5.1 printable text input is ASCII-only. UTF-8 keyboard decoding is deferred; Backspace over existing UTF-8 text must delete a complete code point.
- Normal navigation is line-local for horizontal movement, supports both `hjkl` and arrows, and does not bind bare `q`. Insert Left/Right can cross line breaks. Sticky vertical `desired_column` is deferred.
- Cursor offsets remain valid byte offsets in `[0, length]`. The display/cursor column unit in §9 remains open and is not resolved by this keymap decision.
- Command matching is exact: `q` and `q!` request quit, empty submission is silent, other commands report unknown command, and whitespace is not trimmed. The controller enforces the 63-byte command limit.

---

