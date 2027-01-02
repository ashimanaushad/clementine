# P7.2 IPC protocol v2

This is the wire contract for local client/session communication. The codec,
transport and single-session dispatcher implement this contract.

## Envelope

All offsets below are in bytes. The header is exactly 20 bytes.

| Offset | Width | Field |
|---:|---:|---|
| 0 | 4 | Raw magic bytes `CLM1` |
| 4 | 2 | `version:u16`, 2 |
| 6 | 2 | `message_type:u16` |
| 8 | 8 | `request_id:u64` |
| 16 | 4 | `payload_length:u32` |

The length counts payload bytes after the header. There is no outer length
prefix. All multibyte integers are big-endian. Use safe Rust
`u16/u32/u64::to_be_bytes` and corresponding `from_be_bytes` methods.
Wire fields are limited to `u8`, `u16`, `u32`, `u64`, and raw byte slices.
Never serialize native layouts, Rust enum discriminants, `usize`, or `isize`.
No unsafe code, transmute, or native repr(C) encoding is needed.

Protocol v2 is not wire-compatible with v1. The server supports v2 only; a
v1 client receives ERROR(VersionMismatch, supported_version=2) and is closed.

| Constant | Value |
|---|---:|
| PROTOCOL_VERSION | 2 |
| HEADER_BYTES | 20 |
| PROTOCOL_MAX_PAYLOAD_BYTES | 1,048,576 |
| EDIT_FIXED_BYTES | 32 |
| EDIT_FRAME_MAX_TEXT_BYTES | 1,048,544 |
| PROTOCOL_MAX_EDIT_TEXT_BYTES | 1,048,528 |
| WELCOME_FIXED_BYTES | 20 |
| PROTOCOL_MAX_WELCOME_DOC_BYTES | 1,048,556 |
| CLIENT_ROSTER_FIXED_BYTES | 4 |
| CLIENT_ROSTER_ENTRY_BYTES | 8 |
| PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS | 131,071 |
| UPDATE_FIXED_BYTES | 48 |
| SNAPSHOT_FIXED_BYTES | 12 |
| PROTOCOL_MAX_SNAPSHOT_DOC_BYTES | 1,048,564 |
| PROTOCOL_MAX_FRAME_BYTES | 1,048,596 |

The body limit includes metadata. The engine's MAX_PAYLOAD remains 1 MiB of
text. An accepted edit must also fit an UPDATE, whose fixed fields occupy
48 bytes. Therefore the effective v1 edit text cap is 1,048,528 bytes
(minimum of the EDIT and UPDATE capacities). No implicit splitting occurs.
WELCOME and SNAPSHOT have separate limits derived by subtracting their fixed
sizes. Reject a join or snapshot that cannot fit with ERROR(LimitExceeded),
then close. Chunked snapshots are deferred.

Use checked addition for frame sizes and checked conversion of wire offsets
with `usize::try_from`. Conversion failure returns a typed error. For variable
bodies compare the declared length against the result of
`payload_length.checked_sub(FIXED_BYTES)`, using checked conversions as needed.

## Messages

Zero is an invalid type tag. C means client and S means server. All lengths
are exact. The operation layout is defined below.

| Tag | Message | Direction | State | Request ID | Payload |
|---:|---|---|---|---|---|
| 1 | HELLO | C → S | Before join | Nonzero | Empty |
| 2 | WELCOME | S → C | Join response | Echo | client_id:u64, revision:u64, doc_len:u32, doc_bytes |
| 3 | EDIT | C → S | Joined | Nonzero | base_revision:u64, operation |
| 4 | EDIT_OK | S → C | Edit response | Echo | revision:u64, changed:u8 |
| 5 | EDIT_REJECTED | S → C | Edit response | Echo | error_code:u16, current_revision:u64 |
| 6 | UPDATE | S → C | Joined | 0 | origin_client_id:u64, base_revision:u64, new_revision:u64, operation |
| 7 | CURSOR | C → S | Joined | Nonzero | revision:u64, position:u64 |
| 7 | CURSOR | S → C | Joined | 0 | client_id:u64, revision:u64, position:u64 |
| 8 | LEAVE | C → S | Joined | Nonzero | Empty |
| 9 | ERROR | S → C | Setup or joined | 0 | error_code:u16, supported_version:u16 |
| 10 | CLIENT_LEFT | S → C | Joined | 0 | client_id:u64 |
| 11 | RESYNC_REQUEST | C → S | Joined | Nonzero | Empty |
| 12 | SNAPSHOT | S → C | Resync response | Echo | revision:u64, doc_len:u32, doc_bytes |
| 13 | CLIENT_ROSTER | S → C | Join follow-up | 0 | client_count:u32, client_ids:u64[client_count] |
| 14 | CLIENT_JOINED | S → C | Joined | 0 | client_id:u64 |

Document and operation text lengths count raw UTF-8 bytes. Empty documents
are valid. Fixed bodies have no trailing bytes. Variable bodies must contain
exactly the declared number of text bytes after their fixed fields.

### Operation

Offsets are relative to the start of the operation.

| Offset | Width | Field |
|---:|---:|---|
| 0 | 1 | kind:u8 |
| 1 | 3 | Reserved, zero |
| 4 | 8 | start:u64 |
| 12 | 8 | end:u64 |
| 20 | 4 | bytes_len:u32 |
| 24 | Variable | bytes |

Kind tags are 1=Insert, 2=Delete, 3=Replace. Zero is invalid. Encoders write
zero reserved bytes and decoders require zero. Require start <= end, equal
endpoints for Insert, and zero text bytes for Delete. EDIT text must also satisfy PROTOCOL_MAX_EDIT_TEXT_BYTES
so the resulting UPDATE fits. A well-framed EDIT exceeding this cap receives
EDIT_REJECTED(Limit). Check NUL before UTF-8
validation, matching Rope. The engine checks document bounds and UTF-8
boundaries. Ranges are half-open.

### Identity and ordering

The session assigns nonzero client IDs unique within the session, starting
at 1. Client messages carry no client ID. The session stamps edits and cursor
broadcasts with the connection's assigned ID. Nonzero request IDs correlate
requests and responses and are unique among outstanding requests on a
connection. CURSOR and LEAVE are one-way and receive no acknowledgement.
Zero identifies unsolicited server messages.

HELLO is valid once before WELCOME. All other client messages require a
joined connection. LEAVE ends the connection. CLIENT_LEFT also covers other
disconnects. ERROR is fatal.

After a successful HELLO, the server sends WELCOME with the assigned ID and
document, followed by CLIENT_ROSTER. The roster includes the joining client
and all currently joined clients, in ascending ID order. A CLIENT_ROSTER must
contain at least one nonzero, strictly increasing ID and exactly the number of
IDs declared by client_count. The payload must fit PROTOCOL_MAX_PAYLOAD_BYTES;
therefore a roster can contain at most 131,071 IDs. If adding a client would
exceed this limit, reject the join with ERROR(LimitExceeded) without changing
the roster or consuming an ID.

CLIENT_JOINED carries exactly one nonzero client ID.
After registration, send CLIENT_JOINED to every previously joined client and
not to the joining client. CLIENT_JOINED and CLIENT_ROSTER are unsolicited
messages with request_id=0. On LEAVE or disconnect, remove the client once and
broadcast the existing CLIENT_LEFT message once to the remaining clients.
Client IDs remain session-unique and are not reused.

EDIT_OK echoes the request ID and accepts only changed=0 or changed=1.
A no-op retains the revision and produces no UPDATE. For a changed edit,
broadcast UPDATE to every joined client, including the origin, in revision
order. The origin must avoid applying its edit twice. Preserve the accepted
request's operation bytes when constructing UPDATE. Engine Accepted contains
metadata only and cannot supply those bytes.

CURSOR positions are zero-based UTF-8 byte offsets in the named revision.
Drop reports with a different revision or an invalid document boundary without
closing the connection. Display column units remain a separate UI decision.

EDIT_REJECTED includes the authoritative current revision. After a stale
rejection or UPDATE revision gap, the client requests a snapshot. Install the
snapshot and apply only subsequent updates matching its revision. The session
must order snapshot responses and subsequent updates consistently.

## Decode and stream contract

1. Accumulate the complete header across reads. Process coalesced frames
   independently. EOF between frames is a normal disconnect; EOF within a
   header or payload is an incomplete frame.
2. Check magic, then version. Bad magic closes without a response. On version
   mismatch send ERROR(VersionMismatch, supported_version=2) with the server's
   header version, then close.
3. Check the payload limit before allocating a payload buffer. An excessive
   length, including u32::MAX, produces ERROR(FrameTooLarge) and closure.
4. Check message type, direction, state and request ID rules.
5. Accumulate exactly the declared payload. Validate fixed or variable length,
   tags, reserved bytes, booleans, operation shape, NUL and UTF-8. Convert
   offsets with checked conversions. Use checked arithmetic and bounded slice
   access; return typed errors for incomplete fields.
6. Dispatch only complete valid messages.

Client request IDs are nonzero. Payload decoders consume the exact declared
body; trailing bytes and nonzero reserved operation bytes are malformed.
Client-to-server tags are HELLO, EDIT, CURSOR, LEAVE and RESYNC_REQUEST.
Receiving a known server-only tag from a client returns
ERROR(InvalidDirection) and closes the connection.

Malformed frames, unknown types, invalid direction or state are fatal.
Send ERROR when a response can be framed, then close. Engine rejections use
EDIT_REJECTED and keep the connection open. Stale cursors are dropped.

Socket I/O, interrupted and nonblocking reads/writes, short writes, broken
connections, socket discovery and permissions are deferred to P6.2+.

## Error codes

Codes are u16. Zero means no error and is invalid in ERROR and EDIT_REJECTED.

| ID | Name | Outcome |
|---:|---|---|
| 1 | VersionMismatch | Close |
| 2 | FrameTooLarge | Close |
| 3 | MalformedFrame | Close |
| 4 | UnknownType | Close |
| 5 | InvalidDirection | Close |
| 6 | InvalidState | Close |
| 7 | LimitExceeded | Close |
| 8 | InternalError | Close |
| 100 | InvalidOp | Reject edit |
| 101 | StaleRevision | Reject edit |
| 102 | Range | Reject edit |
| 103 | Utf8 | Reject edit |
| 104 | Nul | Reject edit |
| 105 | Limit | Reject edit |
| 106 | RevisionOverflow | Reject edit |

Codes 100–106 map one-to-one to the corresponding engine::Error variants.
There is no Alloc variant. Reserve 200–299 for future authorization codes and
300–399 for chunked snapshot extensions. Neither range has active v1 codes.

## Protocol v2 contract tests

Automate with cargo test when the codec is implemented.

- Round-trip every message, both cursor directions, all kinds and error codes.
- Check golden vectors for header offsets, tags, byte order and reserved bytes.
- Test empty text, exact limits, one byte over each limit, and frame arithmetic.
- Split frames at every byte boundary and concatenate multiple frames.
- Test clean EOF, partial header and partial payload.
- Test bad magic, version mismatch, u32::MAX length and unknown types.
- Test wrong direction, state, request IDs and trailing or truncated fields.
- Accept boolean 0 and 1 only; reject nonzero reserved bytes.
- Test UTF-8, malformed UTF-8, NUL precedence and CRLF preservation.
- Test reversed ranges, Insert/Delete constraints and document boundaries.
- Test u64-to-usize conversion on the target width.
- Test no-op acknowledgements, revision gaps, stale rejection and snapshots.
- Test assigned client IDs, cursor revision handling and departure events.
- Test v2 roster and join message golden vectors, exact lengths, ID ordering,
  maximum roster size, and request ID rules.
- Test that v1 clients receive a version mismatch from the v2-only server.
- Test initial and late-join rosters, join notifications, leave/disconnect
  notifications, and atomic rejection when a roster cannot fit.

## Session shutdown

The server uses one thread and nonblocking Unix sockets. A turn limits the
number of accepts, incoming frames per connection, and outgoing frames per
connection. The stop flag is checked during the turn as well as between turns.

A disconnect removes the client once. An incomplete frame is discarded.
Stopping the server closes the listener and all connections, discards pending
replies, and removes the socket path. Shutdown never waits for clients to read
or finish sending. The shutdown method is safe to call more than once.
