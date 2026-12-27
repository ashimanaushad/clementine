# P5.1 Minimal Modal Keymap

This document specifies the library-agnostic keyboard-to-intent boundary for
Normal, Insert, and Command modes. `keymap_translate()` maps a mode and
normalized `KeyEvent` to one `ModalAction`. It does not know about ncurses,
Rope, Documents, cursor positions, or document mutation. The controller applies
edit intents and handles mode state, command-buffer state, resize, status, and
quit.

## Normal mode

| Key/event | Action |
|---|---|
| `i` | Enter Insert |
| `:` | Enter Command; controller resets command buffer |
| `h` / Left | Move left, stopping at LF on the current line |
| `l` / Right | Move right, stopping at LF on the current line |
| `j` / Down | Move down, clamped to target line end |
| `k` / Up | Move up, clamped to target line end |
| Escape | No-op; remain Normal |
| `q`, Backspace, Enter, other characters, controls, unknown events | No-op |
| Resize | Resize action; preserve all editor state |

Sticky `desired_column` is deferred. Bare `q` is deliberately unbound; use
`:q` or `:q!`. The legacy mock `src/ui.c` still exits on bare `q` until P5.2
wires in this keymap. Deferred Normal bindings: `a`, `A`, `I`, `o`, `O`, `x`,
`dd`, `0`, `$`, `w`, `b`, `u`, `Ctrl-r`, and Delete.

## Insert mode

| Key/event | Action |
|---|---|
| Printable ASCII `32..126` | Insert that one character |
| Enter | Insert LF (`\n`) |
| Backspace | Delete previous UTF-8 code point |
| Escape | Enter Normal, keeping cursor in `[0, length]` |
| Left / Right | Move by adjacent code point; may cross line breaks |
| Up / Down | Move vertically, clamped to target line end |
| Tab, other controls, non-ASCII bytes, unknown events | No-op |
| Resize | Resize action; preserve mode, text, cursor, and command buffer |

Normal `h`/`l` are line-local while Insert Left/Right may cross LF. This keeps
the existing Insert arrow behavior and gives Normal navigation explicit line
bounds. `\r` remains stored content; CRLF is two ordinary bytes, while any
recognized Enter key is normalized to insertion of LF.

P5.1 accepts ASCII only. `getch()` can return UTF-8 as separate raw bytes;
bytes `128..255` therefore produce no insert intent and must never be passed
individually to `engine_apply()`. Wide-character input through `get_wch()` or a
UTF-8 input accumulator is deferred. Backspace still has to find the previous
code-point boundary because a loaded document may already contain UTF-8; it
must not delete `[cursor-1, cursor)` blindly. Combining marks are individual
code points here, not grapheme clusters.

## Command mode

| Key/event | Action |
|---|---|
| Printable ASCII `32..126` | Append character; controller caps at 63 bytes plus NUL |
| Backspace | Remove last byte; empty buffer is a no-op and stays Command |
| Enter | Submit command |
| Escape | Cancel, clear buffer, return Normal without error |
| Arrows, Tab, controls, non-ASCII bytes, unknown events | No-op |
| Resize | Resize action; preserve command buffer and mode |
| Resize | Resize action; preserve command buffer and mode |

On submission, the controller clears the command buffer and returns to Normal,
unless the exact command is `q` or `q!`, which requests quit. Empty command is
a silent no-op. Other commands show an unknown-command status. Matching is
exact; whitespace is not trimmed (` q` and `q ` are unknown). Excess input
beyond 63 bytes is ignored safely without leaving Command mode.

## Event and action boundary

The ncurses adapter converts `getch()` results to library-agnostic event kinds:
None, Character, Escape, Enter, Backspace, Left, Right, Up, Down, and Resize.
Only the adapter knows `KEY_*`, `ERR`, and terminal escape sequences. It
normalizes `KEY_BACKSPACE`, `127`, and `8` to Backspace, and `\n`, `\r`, and
`KEY_ENTER` to Enter. `keypad(stdscr, TRUE)` is needed for special keys.
Standalone Escape versus escape-prefixed arrow/Alt/function sequences depends
on terminal parsing and `ESCDELAY`; unknown/stray input is a no-op. This also
applies over SSH.

The processor emits typed intents only. The controller resolves document
positions, applies `EditOperation` through `engine_apply()`, maps cursors with
`engine_map_cursor()`, and handles status and quit. Resize must not change mode,
clear command text, drop edits, or insert bytes, including when zero rows are
visible. SIGINT stays out-of-band in `main.c`; it returns process status 130.
NUL and raw control bytes are never insert intents (`ENGINE_ERR_NUL` applies to
NUL; engine offsets and edit endpoints must also remain UTF-8 boundaries).

`DECISIONS.md` §9 still leaves the display/cursor column unit open. This
keymap does not choose that unit; vertical movement implementation must wait
for its resolution. Rope and engine edit offsets remain UTF-8 byte offsets,
with valid cursor offsets in `[0, length]`.

## Regression and deferred integration

Once P5.2 wires the processor into `src/ui.c`, the existing smoke-test input
`i` + 4300 `a` bytes + Escape + `:` + 100 `x` bytes + `\r:q\r` remains valid
and should exit with status 0. Input and command overflow are ignored safely.
P5.1 does not wire the processor into the TUI, decode multibyte keyboard input,
implement code-point cursor helpers, or change the legacy mock UI behavior.
