# Clementine – Architecture Decisions

## 1. Text Indexing
- Rope offsets and lengths count UTF-8 bytes. Valid positions are `[0, rope_length(rope)]`.
- Edit and extraction ranges are half-open: `[start, end)`, with `0 <= start <= end <= rope_length(rope)`.
- Every position and range endpoint must lie on a UTF-8 code-point boundary. Rope input is fully validated as UTF-8; malformed, overlong, surrogate, out-of-range, and truncated encodings are rejected.
- Grapheme clusters and display-cell widths are outside the Rope indexing contract. A combining mark may have its own byte range.
- Store newline (`\n`, `0x0A`) as a normal byte. It counts in length and offsets; there is no implicit trailing newline or sentinel.
- Preserve carriage return (`\r`) and CRLF as input bytes. `\r\n` is two bytes and may be split between the two ASCII characters. UI Enter-key normalization is separate.
- Embedded NUL bytes within the explicit input length are rejected. A terminating NUL outside that length is not Rope content.

## 2. Implementation language and ownership

On 2026-12-31 the project owner selected Rust as the primary implementation
language. Cargo replaces the C Makefile. Rust ownership and borrowing replace
manual allocation and cleanup. The Rope owns its tree, and edits borrow input
byte slices for the duration of the call. Extracted text is an owned String.

Expected validation failures return typed errors. Failed edits leave the
document and revision unchanged. Standard Rust allocations can abort on
out-of-memory; the former C allocator-injection contract is no longer provided.

## 3. Rope and editing API

The Rope uses a persistent AVL tree with bounded UTF-8 leaves and cached byte
lengths. Public offsets are byte offsets and ranges are half-open. Inputs
reject embedded NUL and malformed UTF-8. Edits validate boundaries before
committing a new root. Newlines and CRLF are preserved.

The Document owns the Rope and a u64 revision. Edit operations carry client,
request and base-revision IDs. Stale revisions are rejected and nonempty
operations advance the revision. Payloads are limited to 1 MiB. Cursor mapping
uses explicit left or right affinity. See the Rust module APIs for signatures.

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
- Use the 20-byte fixed header in `docs/PROTOCOL.md`. Its embedded u32 length counts payload bytes; there is no outer prefix.
- Include protocol version and message type.
- Maximum message body size: 1 MiB including metadata. Snapshot and edit text limits are derived from their fixed fields.
- Do not transmit native memory layouts.
- Encode payload fields explicitly.

## 8. Client IDs
- Session Process assigns a unique ID to every connected client.
- IDs are unique within a session.
- Remove disconnected clients from the active client list.
- Include client ID in cursor updates.

## 9. Cursor Position
- Wire cursors use zero-based UTF-8 byte offsets at a specified revision.
- Display line/column units remain a separate UI decision.
- Every cursor update includes the sender's client ID.
- See `docs/PROTOCOL.md` for cursor validation and stale-report handling.

## 10. Session Process Architecture
- Use a single-threaded event loop initially.
- Handle client connections and edit requests sequentially.
- Session Process owns the authoritative document.
- Broadcast accepted edits to connected clients.

## 11. Stale Edit Protection
- Every document change increments a revision number.
- Every edit request includes the revision the client is working from.
- Reject requests with outdated revisions.
- Return the current revision in EDIT_REJECTED. Clients request a SNAPSHOT after a stale rejection or revision gap, subject to the v1 size limit.

## 12. Session Discovery
- Initial socket path: `/tmp/clementine.sock`.
- Session Process creates the socket on startup.
- Restrict socket permissions to the owner (`0600`).
- Remove the socket during normal shutdown.

## P7 Session Process CLI and lifecycle
- `clementine --serve [SOCKET_PATH]` starts a foreground authoritative session; `--new` is an alias. The default path is `/tmp/clementine.sock`.
- The socket parent directory must exist. Binding fails when the path already exists; startup never removes an unknown path.
- The initial document is empty. Loading and persistence are separate work.
- SIGINT and SIGTERM request orderly shutdown. The listener and client streams close and the socket path is removed.
- Client registration occurs only after HELLO. The connection receives a monotonically allocated, session-unique ID; no client message carries an authoritative ID.
- The single-threaded server processes complete requests in event-loop order. Changed edits advance the document revision exactly once; no-op edits retain it and are not broadcast.
- Requests follow the Phase 6 protocol contract: nonzero request IDs, exact payload lengths, zero reserved fields, stale edit rejection with the current revision, and server-assigned operation identity. `DECISIONS.md` did not contain the referenced label P0.2.e; the concrete stale-edit rule remains §11 and `docs/PROTOCOL.md`.

## 13. P5.1 Modal Keymap
- The finalized minimal keymap and terminal/encoding edge cases are specified in `docs/KEYMAP.md`.
- Keyboard input is normalized to library-agnostic events and translated to typed modal intents. The keymap does not depend on ncurses and does not mutate the document.
- P5.1 printable text input is ASCII-only. UTF-8 keyboard decoding is deferred; Backspace over existing UTF-8 text must delete a complete code point.
- Normal navigation is line-local for horizontal movement, supports both `hjkl` and arrows, and does not bind bare `q`. Insert Left/Right can cross line breaks. Sticky vertical `desired_column` is deferred.
- Cursor offsets remain valid byte offsets in `[0, length]`. The display/cursor column unit in §9 remains open and is not resolved by this keymap decision.
- Command matching is exact: `q` and `q!` request quit, empty submission is silent, other commands report unknown command, and whitespace is not trimmed. The controller enforces the 63-byte command limit.

---

