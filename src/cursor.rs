//! Cursor movement over UTF-8 byte offsets.
pub fn previous(text: &str, cursor: usize) -> usize {
    text[..cursor]
        .char_indices()
        .next_back()
        .map_or(0, |(i, _)| i)
}

pub fn next(text: &str, cursor: usize) -> usize {
    text[cursor..]
        .chars()
        .next()
        .map_or(cursor, |c| cursor + c.len_utf8())
}

pub fn vertical(text: &str, cursor: usize, down: bool) -> usize {
    let start = text[..cursor].rfind('\n').map_or(0, |i| i + 1);
    let column = cursor - start;
    let (target, end) = if down {
        let Some(nl) = text[cursor..].find('\n') else {
            return cursor;
        };
        let target = cursor + nl + 1;
        (
            target,
            text[target..].find('\n').map_or(text.len(), |i| target + i),
        )
    } else {
        if start == 0 {
            return cursor;
        }
        let end = start - 1;
        (text[..end].rfind('\n').map_or(0, |i| i + 1), end)
    };
    let mut pos = target + column.min(end - target);
    while !text.is_char_boundary(pos) {
        pos -= 1;
    }
    pos
}
