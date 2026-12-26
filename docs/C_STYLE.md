# C Coding and Build Conventions

## C standard and warnings

Use C11. The default build enables `-Wall -Wextra -Wpedantic -Werror`; fix warnings instead of suppressing them. POSIX declarations are enabled with `_POSIX_C_SOURCE=200809L` because the terminal entry point uses `sigaction()`.

## Naming and layout

- Functions and variables use `snake_case`.
- Constants and macros use `UPPER_SNAKE_CASE`.
- Struct types use `PascalCase`.
- Header filenames use lowercase with underscores.
- Header guards use `CLEMENTINE_<FILE_BASENAME>_H`, for example `CLEMENTINE_UI_H`.
- Use four spaces for C indentation and keep functions small.

## Errors and diagnostics

- Integer-returning reusable functions return `0` on success and `-1` on failure.
- Pointer-returning functions return `NULL` on failure.
- Reusable functions report errors to their caller and do not call `exit()` or print debug logs.
- `main()` maps normal exit to `0`, startup failure to `1`, and SIGINT interruption to `130`.
- Startup diagnostics go to stderr, one line each, in the form `clementine: error: <message>\n`. Runtime UI messages stay in the TUI status line.

## Temporary entry point

`src/main.c` starts the current temporary mock TUI shell. It is useful for checking terminal startup, input, and shutdown; document edits are not yet connected to the Rope, session, or IPC layers.

## Build dependencies

The build needs a C11 compiler, Make, and the ncurses wide-character development library. The smoke test needs Python 3 and a Unix-like system with pseudo-terminal support. The Makefile links `ncursesw` directly and does not require `pkg-config`.

## Exact commands

Build:

```sh
make
```

Run the automated smoke test:

```sh
make test
```

Rebuild from a clean state and run the smoke test:

```sh
make clean && make && make test
```

Build with debug symbols:

```sh
make debug
```

Build with AddressSanitizer and UndefinedBehaviorSanitizer, then run the smoke test:

```sh
make sanitize && make test
```

Run the smoke test script directly:

```sh
./tests/smoke_test.py
```

Start the built program under GDB:

```sh
gdb ./build/clementine
```

Generated files live in `build/`; `make clean` removes that directory.
