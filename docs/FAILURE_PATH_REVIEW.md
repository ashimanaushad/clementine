# Failure paths

The Rust Rope and editing engine validate input before committing changes.
Invalid UTF-8, NUL, ranges, stale revisions and payload limits return typed
errors. Revision overflow is checked. Standard allocation failure may abort the
process. Deterministic allocator injection from the C implementation is deferred.

The terminal guard calls endwin on normal return and unwinding. SIGINT requests
a clean exit with status 130. ncurses initialization and rendering failures are
reported after terminal cleanup. PTY tests cover startup and editing; terminal
library failures and forced allocation failures are not exhaustively tested.
