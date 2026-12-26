# Memory and Failure-Path Review

## Rope edit transactions

`rope_delete()` and `rope_replace()` build partial edits in a private transaction
while retaining the original root. Allocation failure rolls back transaction-
owned nodes and leaves the original bytes and length unchanged. Replacement
publishes its root only after the inserted text and all joins succeed; it never
commits a deletion before a possibly failing insertion. Full-document deletion
uses the canonical empty root and does not allocate.

## Scope

Current TUI implementation: `src/main.c`, `src/ui.c`, and `include/ui.h`.

## Ownership and buffers

- The current C application uses no `malloc()`, `calloc()`, `realloc()`, or `free()` calls.
- `ui_run()` owns fixed-size document, command, and status arrays for the duration of the event loop. Their lengths are tracked separately from capacity and NUL termination.
- The UI API does not accept or return heap pointers. The UI module owns the ncurses terminal state after successful `ui_init()` and releases it through `ui_shutdown()`.
- Document insertion checks available capacity; command insertion stops before its terminator slot; backspace and insertion validate cursor/length relationships before moving bytes.
- Allocation-failure testing is not applicable to these current modules because they do not allocate heap memory.

## Checked failures and cleanup

- `main()` checks both `sigemptyset()` and `sigaction()` before starting ncurses.
- `ui_init()` checks locale setup and terminal initialization. If a setup operation fails after `initscr()`, it attempts `endwin()` before returning an error.
- `curs_set()` is optional because terminals may not support cursor visibility changes.
- `ui_run()` returns an error when input or rendering operations fail. SIGINT is treated as a normal interrupted exit so the caller can restore the terminal.
- `ui_shutdown()` reports whether terminal restoration succeeded. The entry point calls it before printing runtime errors.
- No reusable UI function calls `exit()` or writes debug messages to stdout/stderr.

## Runtime terminal operations

The event loop checks results from `getch()`, `erase()`, `mvaddnstr()`, `mvaddch()`, `move()`, `refresh()`, and `clearok()`. Drawing is clipped to the available terminal width. A failed input read or render returns a `UiResult` to `main()`; the terminal is restored before the diagnostic is written.

## Remaining limits

- The mock editor remains ASCII-only and uses fixed buffers; it is not the future Rope or file API.
- There are no allocation sites to exercise with allocation-failure injection.
- The current smoke test covers startup and `:q`, not every ncurses failure. Terminal-library failures that cannot be produced reliably in a PTY are covered by reviewed return paths.
- Future modules that allocate memory must add deterministic allocation-failure checks alongside their actual allocations. Do not infer those results from this no-heap UI review.
