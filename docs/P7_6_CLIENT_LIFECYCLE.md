# P7.6 - Client Lifecycle Management

## Objective

Handle client join, graceful leave, disconnect, and server
shutdown while ensuring client state is removed exactly once.

## Implementation

The lifecycle implementation is present in `src/session.rs`.

- `Session::leave()` removes a registered client.
- Repeated leave operations do not produce duplicate removals.
- `SessionServer::remove()` removes disconnected connections.
- `remove_deferred()` handles connections with pending registration.
- `shutdown()` handles server shutdown and client cleanup.

## Test Coverage

The following tests cover the lifecycle requirements:

- Session leave and repeated leave behavior.
- Graceful client leave notification.
- Disconnect does not stop other clients.
- Disconnect during header or payload.
- Leave during pending registration.
- Idempotent server shutdown.

## Verification

Command:

```bash
cargo test
