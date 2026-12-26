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

## Ownership and bounded data

- Public headers document pointer ownership, mutability, retention, lifetime, and cleanup responsibility.
- Inputs are borrowed for the duration of a call unless a contract explicitly transfers ownership. A module that needs input after return must copy it or document the retained lifetime.
- A function returning allocated memory transfers ownership to the caller and documents how to release it and how many bytes are valid.
- Byte buffers carry an explicit length. Writable buffers also carry a capacity. Do not use a NUL terminator as the only length contract.
- Check size arithmetic before allocation or indexing. Mutating operations document whether failure leaves the original object unchanged.
- The current mock TUI uses fixed arrays with separate lengths and has no heap allocations.

## Errors and diagnostics

- Reusable functions return a `UiResult` or another documented module result; they do not call `exit()`.
- The application entry point chooses process status after reusable modules return and cleanup has run.
- Reusable modules do not print debug logs.
- Startup/runtime failure messages go to stderr only before ncurses starts or after the terminal has been restored. User-facing messages during editing belong in the TUI.
- Debug logging is disabled by default. Any future runtime debug log must use a destination separate from the active terminal stream.
- `main()` returns `0` on normal exit, `1` on failure, and `130` after SIGINT.

## Build dependencies

The build needs a C11 compiler, Make, and the ncurses wide-character development library. The smoke test needs Python 3 and a Unix-like system with pseudo-terminal support. The Makefile links `ncursesw` directly and does not require `pkg-config`.

## Build and test commands

Build the normal program:

```sh
make
```

Run the normal PTY smoke test:

```sh
make test
```

Build and test from a clean generated-output directory:

```sh
make clean && make test
```

Build the separate debug executable and run its smoke test:

```sh
make debug
make test-debug
```

Start the debug executable under GDB:

```sh
gdb --args ./build/debug/clementine
```

Useful GDB commands:

```text
break main
run
next
step
continue
backtrace full
frame 0
info locals
quit
```

Build and run the AddressSanitizer and UndefinedBehaviorSanitizer executable:

```sh
make sanitize
make test-sanitize
```

Sanitizers only inspect paths exercised by tests. Record the compiler, command, and output when reporting a sanitizer result.

Run the smoke test directly with the normal binary:

```sh
./tests/smoke_test.py
```

The test also accepts `CLEMENTINE_BIN=/path/to/program` to select another build variant. Generated files live in `build/`; `make clean` removes that directory.
