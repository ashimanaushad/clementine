//! Convert valid UTF-8 byte offsets to zero-based line and column positions.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PositionError {
    Range,
    Utf8,
}

pub fn from_offset(
    bytes: &[u8],
    offset: usize,
    codepoints: bool,
) -> Result<(usize, usize), PositionError> {
    if offset > bytes.len() {
        return Err(PositionError::Range);
    }
    if bytes.contains(&0) {
        return Err(PositionError::Utf8);
    }
    let prefix = std::str::from_utf8(&bytes[..offset]).map_err(|_| PositionError::Utf8)?;
    let line = prefix.bytes().filter(|&b| b == b'\n').count();
    let tail = prefix.rsplit('\n').next().unwrap_or("");
    Ok((
        line,
        if codepoints {
            tail.chars().count()
        } else {
            tail.len()
        },
    ))
}
