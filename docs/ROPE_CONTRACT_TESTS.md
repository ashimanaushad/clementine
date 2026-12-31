# Rope contract tests

Run `cargo test --test rope` for UTF-8, NUL, range, empty document, atomic
failure, repeated edits and randomized reference comparisons. Run
`cargo test --test engine` for revision, cursor and modal behavior.

The Rope stores byte lengths and validates code-point boundaries. Extract
returns an owned String. Rust allocation failures are not injected by this suite.
