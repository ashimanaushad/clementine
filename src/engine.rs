//! The document owns its rope and revision. Edits commit only after validation.
use crate::rope::{Rope, RopeError};

pub const MAX_PAYLOAD: usize = 1_048_576;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    InvalidOp,
    StaleRevision,
    Range,
    Utf8,
    Nul,
    Limit,
    RevisionOverflow,
}

impl From<RopeError> for Error {
    fn from(e: RopeError) -> Self {
        match e {
            RopeError::Range => Self::Range,
            RopeError::Utf8 => Self::Utf8,
            RopeError::Nul => Self::Nul,
            RopeError::Limit => Self::Limit,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Insert,
    Delete,
    Replace,
}

#[derive(Debug, Clone, Copy)]
pub struct Edit<'a> {
    pub kind: Kind,
    pub start: usize,
    pub end: usize,
    pub payload: &'a [u8],
    pub client_id: u64,
    pub request_id: u64,
    pub base_revision: u64,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Accepted {
    pub kind: Kind,
    pub start: usize,
    pub end: usize,
    pub payload_length: usize,
    pub client_id: u64,
    pub request_id: u64,
    pub base_revision: u64,
    pub new_revision: u64,
    pub changed: bool,
}

#[derive(Debug, Default)]
pub struct Document {
    rope: Rope,
    revision: u64,
}

impl Document {
    pub fn new() -> Self {
        Self::default()
    }
    pub fn from_bytes(bytes: &[u8]) -> Result<Self, Error> {
        Ok(Self {
            rope: Rope::from_bytes(bytes)?,
            revision: 0,
        })
    }
    pub fn len(&self) -> usize {
        self.rope.len()
    }
    pub fn is_empty(&self) -> bool {
        self.rope.is_empty()
    }
    pub fn revision(&self) -> u64 {
        self.revision
    }
    pub fn extract(&self, start: usize, end: usize) -> Result<String, Error> {
        Ok(self.rope.extract(start, end)?)
    }
    pub fn serialize(&self) -> String {
        self.rope.extract(0, self.len()).unwrap()
    }
    pub fn apply(&mut self, op: &Edit<'_>) -> Result<Accepted, Error> {
        validate_op(op)?;
        if op.base_revision != self.revision {
            return Err(Error::StaleRevision);
        }
        self.rope.check_range(op.start, op.end)?;
        if op.payload.len() > MAX_PAYLOAD {
            return Err(Error::Limit);
        }
        let changed = op.start != op.end || !op.payload.is_empty();
        let next = if changed {
            self.revision
                .checked_add(1)
                .ok_or(Error::RevisionOverflow)?
        } else {
            self.revision
        };
        self.rope.replace(op.start, op.end, op.payload)?;
        self.revision = next;
        Ok(Accepted {
            kind: op.kind,
            start: op.start,
            end: op.end,
            payload_length: op.payload.len(),
            client_id: op.client_id,
            request_id: op.request_id,
            base_revision: op.base_revision,
            new_revision: next,
            changed,
        })
    }
}

fn validate_op(op: &Edit<'_>) -> Result<(), Error> {
    if (op.kind == Kind::Insert && op.start != op.end)
        || (op.kind == Kind::Delete && !op.payload.is_empty())
    {
        return Err(Error::InvalidOp);
    }
    Ok(())
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Affinity {
    Left,
    Right,
}

pub fn map_cursor(
    op: &Edit<'_>,
    old_length: usize,
    cursor: usize,
    affinity: Affinity,
) -> Result<usize, Error> {
    if cursor > old_length || op.start > op.end || op.end > old_length {
        return Err(Error::Range);
    }
    validate_op(op)?;
    if op.payload.len() > MAX_PAYLOAD {
        return Err(Error::InvalidOp);
    }
    let inserted = op.payload.len();
    let removed = op.end - op.start;
    let add = |n: usize| n.checked_add(inserted).ok_or(Error::Range);
    if op.start == op.end {
        if cursor > op.start || (cursor == op.start && affinity == Affinity::Right) {
            add(cursor)
        } else {
            Ok(cursor)
        }
    } else if op.kind == Kind::Delete {
        Ok(if cursor >= op.end {
            cursor - removed
        } else {
            cursor.min(op.start)
        })
    } else if cursor <= op.start {
        Ok(cursor)
    } else if cursor < op.end {
        if affinity == Affinity::Left {
            Ok(op.start)
        } else {
            add(op.start)
        }
    } else {
        add(cursor - removed)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn revision_overflow_does_not_modify_document() {
        let mut document = Document::from_bytes(b"kept").unwrap();
        document.revision = u64::MAX;
        let edit = Edit {
            kind: Kind::Insert,
            start: 4,
            end: 4,
            payload: b"!",
            client_id: 1,
            request_id: 2,
            base_revision: u64::MAX,
        };

        assert_eq!(document.apply(&edit), Err(Error::RevisionOverflow));
        assert_eq!(document.serialize(), "kept");
        assert_eq!(document.revision(), u64::MAX);
    }
}
