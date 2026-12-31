# Rust coding and build conventions

Use Rust 2021 with a minimum toolchain version of 1.75. Run `cargo fmt --check`,
`cargo test` and `cargo build` before review. The ncursesw development library
is required for linking. Use Python 3 for the PTY tests described in the README.

Prefer typed results and borrowed inputs. Keep unsafe terminal calls localized,
and restore terminal state through the terminal guard. Rust's standard allocator
does not provide the previous C allocation-failure injection behavior.
