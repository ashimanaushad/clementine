# P7.7 - Protocol Test Client

## Objective

Test the session protocol using protocol clients before connecting
the TUI. Verify that requests are processed and broadcasts are
delivered in strict revision order.

## Implementation

The protocol test client is the `SessionClient` API.

It is already implemented and used by the integration tests.

## Test Coverage

The existing tests verify:

- Two clients connect to one session server.
- Both clients receive the initial document and roster.
- Request A is accepted at revision 1.
- Request B is accepted at revision 2.
- Accepted updates are broadcast in revision order.
- Server-owned client identity is preserved.
- The final document is `AB`.

Relevant tests:

- `two_clients_serialize_requests_and_keep_server_owned_identity`
- `clients_receive_accepted_updates_in_strict_revision_order`

## Verification

Command:

`cargo test --test session_edge_cases`

Result:

25 passed, 0 failed.

## Status

P7.7 protocol test client functionality and test coverage
are already present in the main branch.

This document records the implementation and verification.
