# Two-terminal walkthrough

Run both terminals on the same Unix host. Use a terminal of at least 80×24
for readable status and reverse-video cursors. The minimum usable size is
5 rows by 2 columns. Use the correct TERM setting for your terminal. SSH
terminal settings may affect key decoding and reverse video. Keyboard input is
ASCII-only as described in [KEYMAP.md](KEYMAP.md).

Build once in Terminal A. Running the built binary avoids Cargo build-lock
contention between terminals.

```bash
cd /home/user/clementine
cargo build
SOCKET_PATH=/tmp/clementine-p85.sock
ls -l "$SOCKET_PATH"
```

A missing path is expected. If it exists, check the process holding it with
`lsof "$SOCKET_PATH"` or `ss -xlpn`. Only after verifying that no live
session owns it, remove the stale socket left by an interrupted process.

```bash
rm -- "$SOCKET_PATH"
```

## 1. Start and join

Terminal A

```bash
./target/debug/clementine --new /tmp/clementine-p85.sock
```

Terminal B, from the same checkout

```bash
cd /home/user/clementine
./target/debug/clementine --join /tmp/clementine-p85.sock
```

Expected initial screens (unused rows omitted)

```text
A: Client 1 | rev 0 | Connected | peers 1
   -- NORMAL MODE --
   [empty document]

B: Client 2 | rev 0 | Connected | peers 0
   -- NORMAL MODE --
   [empty document]
```

A peer appears after its cursor report arrives. The initial peer count in B
can remain zero until A moves or edits. The local hardware cursor is
independent of the reverse-video peer cursor. The examples label terminals
and omit blank rows. Bracketed descriptions are annotations, not screen text.

## 2. Insert in A

In A press `i`, type `a`, press Enter, then Escape. Wait for both screens.

```text
A: Client 1 | rev 2 | Connected | peers 1
   -- NORMAL MODE --
   a
   [empty line]

B: Client 2 | rev 2 | Connected | peers 1
   -- NORMAL MODE --
   a
   [empty line]
```

The insertion and newline are two edits. A's local cursor is on line 2,
column 1 and B's is on line 1, column 1. Each sees the other cursor in
reverse video, including a blank cell at end of line. Neither screen contains
a duplicated `a`.

## 3. Move independently

Press `k` in A and `l` in B. Both screens still show `a` followed by a
newline at revision 2.

| Terminal | Local cursor | Reverse-video peer cursor |
|---|---|---|
| A | line 1, column 1 | line 1, column 2 |
| B | line 1, column 2 | line 1, column 1 |

Movement should not shift the text or change the revision.

## 4. Edit in B

In B press `i`, type `b`, then Escape.

```text
A: Client 1 | rev 3 | Connected | peers 1
   -- NORMAL MODE --
   ab
   [empty line]

B: Client 2 | rev 3 | Connected | peers 1
   -- NORMAL MODE --
   ab
   [empty line]
```

A's local cursor remains at line 1, column 1. B's is at line 1, column 3.
Both clients should show exactly three document bytes.

## 5. Rejection and resynchronization

Simultaneous edits can race. An edit submitted against an old revision is
rejected with `EDIT_REJECTED(StaleRevision, current_revision)`. The status
line reports `Rejected: StaleRevision (rev N) - resyncing`. The client requests
a snapshot and resumes after installing it. Retry manually against the
current document. No stale byte offset is silently reused.

For a deterministic demonstration, exit or leave the editors running and use
another shell for these tests, or run them after the walkthrough.

```bash
cargo test --test collaboration stale_future_noop_and_error_precedence
cargo test --test collaboration live_snapshot_recovers_a_simulated_gap
cargo test live_clients_converge_reject_and_disconnect
```

The tests inject a stale revision and verify recovery without relying on
keyboard timing.

## 6. Disconnect and reconnect

In B enter `:q` and press Enter. A retains `ab` and revision 3, removes
B's cursor and shows `Client 2 left`. In A enter Insert mode, move to the
end of the first line with Right, type `c`, and press Escape.

A should show `abc` followed by a newline at revision 4.

In B reconnect

```bash
./target/debug/clementine --join /tmp/clementine-p85.sock
```

```text
A: Client 1 | rev 4 | Connected | peers 1
   abc
   [empty line]

B: Client 3 | rev 4 | Connected | peers 0
   abc
   [empty line]
```

The new client receives the current document and a new ID. Peer counts
reflect received cursor reports and can briefly lag a join or departure.

## 7. Stop the host

Enter `:q` in A. B retains the last document, reports
`Session disconnected - :q to exit` and rejects editing. Enter `:q` in B
to exit. Ctrl-C also restores the terminal and shuts down the host.

```bash
test ! -e /tmp/clementine-p85.sock && echo "Socket removed"
```

A forced kill can leave a socket behind. Follow the verification and cleanup
procedure above before starting another host.

## Automated verification

```bash
cargo fmt --check
cargo test
cargo build
cargo test --test collaboration --test disconnect_reconnect --test remote_cursors
CLEMENTINE_BIN=./target/debug/clementine python3 tests/smoke_test.py
CLEMENTINE_BIN=./target/debug/clementine python3 tests/test_ui.py
```

Running `./target/debug/clementine` without arguments opens the standalone
editor. Invalid arguments, an existing host path, or a missing server fail
before terminal initialization.
