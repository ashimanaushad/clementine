
# Clementine C Coding Conventions

## 1. C Standard
- Use C11 standard.
- Compile with -Wall, -Wextra and -Wpedantic.
- Avoid compiler warnings.

## 2. Naming Conventions
- Functions: snake_case
- Variables: snake_case
- Constants: UPPER_SNAKE_CASE
- Struct types: PascalCase
- Header files: lowercase with underscores.

## 3. Formatting
- Use 4 spaces for indentation.
- Do not use tabs for C code indentation.
- Opening braces stay on the same line.
- Keep functions small and readable.

## 4. Header Files
- Every header file must use include guards.
- Declare public functions in header files.
- Include only the headers required.

## 5. Memory Management
- Every allocated memory block must have a clear owner.
- Free dynamically allocated memory.
- Check allocation failures.

## 6. Error Handling
- Check return values of functions.
- Do not silently ignore errors.
- Use the error conventions defined in DECISIONS.md.

## 7. Git
- Use meaningful commit messages.
- Do not commit generated build files.
- Work on assigned feature branches.
## 8. Logging
- Reusable modules must not print debug messages directly.
- Error information should be returned to the caller.
- Diagnostic messages should use stderr.
- Do not write debug output to the active ncurses screen.
- Debug logging must be disabled by default.


## 9. Debugging and Testing

### Debug Build
Build the project with debugging symbols and without optimization:

```bash
make debug
Run the AddressSanitizer and UndefinedBehaviorSanitizer build and test:
`make sanitize && make test````

### GDB
Run the application using GDB:

```bash
gdb ./build/clementine
```

Useful GDB commands:
- `break main` - Set a breakpoint at main.
- `run` - Start the application.
- `next` - Execute the next line.
- `step` - Step into a function.
- `continue` - Continue execution.
- `backtrace` - Display the call stack.
- `quit` - Exit GDB.

### AddressSanitizer and UndefinedBehaviorSanitizer

Build with sanitizers enabled:

```bash
make sanitize
```

Run the smoke test:

```bash
make test
```

Sanitizers help detect memory errors and undefined behaviour during execution.

### Automated Tests

Run the project's smoke tests:

```bash
make test
```

Clean generated build files:

```bash
make clean
```

## Testing Commands

Run a clean build:
`make clean && make`

Run the smoke test:
`make test`

Run the smoke test directly:
`./tests/smoke_test.py`

Run the debug build:
`make debug`

Run the AddressSanitizer and UndefinedBehaviorSanitizer build and test:
`make sanitize && make test`
