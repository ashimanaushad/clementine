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
