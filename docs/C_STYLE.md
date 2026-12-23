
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
