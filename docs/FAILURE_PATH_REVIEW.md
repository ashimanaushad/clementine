# Memory and Failure-Path Review

## Scope
Person 2 TUI implementation: `src/main.c`, `src/ui.c`, `include/ui.h`.

## Memory Ownership
- No dynamic memory allocation is currently used.
- Document and command buffers are fixed-size local arrays inside `ui_run()`.
- No heap memory ownership is transferred by the UI API.

## Buffer Bounds
- Document insertion checks `length < MAX_TEXT - 1`.
- Command insertion checks available buffer capacity.
- Backspace operations check cursor and command lengths before modifying buffers.
- `memmove()` preserves the document's null terminator.

## Failure Handling and Cleanup
- `main()` checks SIGINT handler setup.
- `ui_init()` checks terminal initialization operations.
- If terminal setup fails after `initscr()`, `endwin()` is called.
- `ui_shutdown()` restores the terminal after the UI loop exits.
- SIGINT causes the UI loop to exit and normal cleanup to run.

## Review Conclusion
The current TUI has no heap allocation, so allocation-failure handling is not applicable. Fixed-buffer bounds and terminal initialization cleanup paths have been reviewed.

Runtime ncurses drawing and input errors are not comprehensively handled yet.

## Source Audit Findings

- No malloc(), calloc(), realloc(), or free() calls exist in the current TUI.
- No direct open(), read(), write(), or close() calls exist in the current TUI.
- sigaction() failure is checked in main().
- getch() returning ERR is converted to EVENT_NONE.
- ncurses initialization failures trigger endwin() cleanup.
- Allocation-failure testing is not applicable because the current TUI does not allocate heap memory.
- Runtime rendering calls such as refresh(), mvprintw(), and mvaddch() do not currently have comprehensive error handling.

## Remaining Limitations

Runtime ncurses drawing failures are not comprehensively handled.
This is documented as a limitation rather than silently treated as verified failure handling.
