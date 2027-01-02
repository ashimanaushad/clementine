//! Pure viewport layout for cursor overlays. Columns follow the UI's byte
//! convention until display-cell widths are supported.
use std::collections::BTreeMap;

use crate::{keymap::Mode, remote_cursors::RemoteCursors, text_position};

#[derive(Debug, Clone, Copy)]
pub struct Viewport {
    pub top: usize,
    pub height: usize,
    pub width: usize,
}

impl Viewport {
    fn rows(self) -> Option<usize> {
        (self.height >= 5 && self.width >= 2).then(|| self.height - 4)
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CursorOverlay<'a> {
    pub client_id: u64,
    pub screen_row: usize,
    pub column: usize,
    pub glyph: &'a str,
}

/// Return the displayed portion of a line, excluding a CR in CRLF.
pub fn display_row(row: &str, has_newline: bool) -> &str {
    if has_newline {
        row.strip_suffix('\r').unwrap_or(row)
    } else {
        row
    }
}

fn document_position(text: &str, offset: usize) -> Option<(usize, usize)> {
    let (line, col) = text_position::from_offset(text.as_bytes(), offset, false).ok()?;
    // At the LF of a CRLF pair the visible position is the end of the row.
    let col = if offset > 0
        && text.as_bytes().get(offset) == Some(&b'\n')
        && text.as_bytes()[offset - 1] == b'\r'
    {
        col.saturating_sub(1)
    } else {
        col
    };
    Some((line, col))
}

fn screen_position(line: usize, col: usize, viewport: Viewport) -> Option<(usize, usize)> {
    let rows = viewport.rows()?;
    let relative = line.checked_sub(viewport.top)?;
    (relative < rows && col < viewport.width - 1).then_some((relative + 3, col))
}

/// Lowest client ID wins when multiple peers occupy the same cell.
pub fn remote_overlays<'a>(
    text: &'a str,
    cursors: &RemoteCursors,
    viewport: Viewport,
) -> Vec<CursorOverlay<'a>> {
    if viewport.rows().is_none() {
        return Vec::new();
    }
    let mut cells = BTreeMap::new();
    for (&client_id, cursor) in cursors.iter() {
        let Some((line, col)) = document_position(text, cursor.position) else {
            continue;
        };
        let Some((screen_row, column)) = screen_position(line, col, viewport) else {
            continue;
        };
        let mut lines = text.split('\n').skip(line);
        let Some(raw) = lines.next() else { continue };
        let row = display_row(raw, lines.next().is_some());
        if col > row.len() || !row.is_char_boundary(col) {
            continue;
        }
        let glyph = if col == row.len() {
            " "
        } else {
            let ch = row[col..].chars().next().unwrap();
            // Reprinting terminal controls can move the cursor or alter the
            // row. Tab and control display policies are outside this layout.
            if ch.is_control() {
                continue;
            }
            let len = ch.len_utf8();
            // Match the byte clipping used when drawing the underlying row.
            if col + len > viewport.width - 1 {
                continue;
            }
            &row[col..col + len]
        };
        cells.entry((screen_row, column)).or_insert(CursorOverlay {
            client_id,
            screen_row,
            column,
            glyph,
        });
    }
    cells.into_values().collect()
}

/// Local hardware cursor placement is independent of peer overlays.
pub fn local_cursor_position(
    text: &str,
    offset: usize,
    viewport: Viewport,
    mode: Mode,
    command: &str,
) -> Option<(usize, usize)> {
    viewport.rows()?;
    if mode == Mode::Command {
        return Some((
            viewport.height - 1,
            command.len().saturating_add(1).min(viewport.width - 1),
        ));
    }
    let (line, col) = document_position(text, offset)?;
    screen_position(line, col, viewport)
}
