# Clementine – Architecture Decisions

## 1. Text Indexing
- Use UTF-8 byte offsets.
- Validate UTF-8 character boundaries before edits.
- Use half-open ranges: `[start, end)`.
- Store newline (`\n`) as a normal byte.

## 2. Memory Ownership
- Rope owns and manages its internal memory.
- `rope_insert()` copies the input text.
- `rope_extract()` returns newly allocated memory.
- The caller must free extracted text.
- `rope_destroy()` releases Rope internal memory.

## 3. Rope API

```c
Rope *rope_create(void);
Rope *rope_from_text(const char *text);
void rope_destroy(Rope *rope);
size_t rope_length(const Rope *rope);
int rope_insert(Rope *rope, size_t pos, const char *text);
int rope_delete(Rope *rope, size_t start, size_t end);
int rope_replace(Rope *rope, size_t start, size_t end, const char *text);
char *rope_extract(const Rope *rope, size_t start, size_t end);
```

### Error Handling
- `0` means success.
- `-1` means error.
- Pointer-returning functions return `NULL` on error.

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

---

