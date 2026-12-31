//! Resumable, synchronous transfers over standard Rust I/O streams.
//!
//! Keep the same buffer and offset when retrying after `WouldBlock`. The caller
//! decides when to retry. An offset of zero starts a new transfer.

use std::fmt;
use std::io::{self, ErrorKind, Read, Write};

#[derive(Debug)]
pub enum TransportError {
    Io(io::Error),
    InvalidOffset { offset: usize, length: usize },
    InvalidTransferCount { count: usize, remaining: usize },
}

impl fmt::Display for TransportError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Io(error) => write!(f, "I/O error: {error}"),
            Self::InvalidOffset { offset, length } => {
                write!(f, "offset {offset} exceeds buffer length {length}")
            }
            Self::InvalidTransferCount { count, remaining } => {
                write!(
                    f,
                    "transfer count {count} exceeds remaining length {remaining}"
                )
            }
        }
    }
}

impl std::error::Error for TransportError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            Self::Io(error) => Some(error),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ReadStatus {
    Complete,
    Eof,
    WouldBlock,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum WriteStatus {
    Complete,
    WouldBlock,
}

/// Fill `buffer`, updating `offset` after each successful read.
///
/// EOF at offset zero is returned as `Eof`. EOF after any progress is an
/// `UnexpectedEof` I/O error. A caller reading a required field must also treat
/// `Eof` as truncation when earlier fields have already been read.
pub fn read_full<R: Read + ?Sized>(
    reader: &mut R,
    buffer: &mut [u8],
    offset: &mut usize,
) -> Result<ReadStatus, TransportError> {
    let length = buffer.len();
    if *offset > length {
        return Err(TransportError::InvalidOffset {
            offset: *offset,
            length,
        });
    }
    while *offset < length {
        let remaining = length - *offset;
        let slice = buffer
            .get_mut(*offset..)
            .ok_or(TransportError::InvalidOffset {
                offset: *offset,
                length,
            })?;
        match reader.read(slice) {
            Ok(0) if *offset == 0 => return Ok(ReadStatus::Eof),
            Ok(0) => {
                return Err(TransportError::Io(io::Error::from(
                    ErrorKind::UnexpectedEof,
                )))
            }
            Ok(count) => advance(offset, count, remaining)?,
            Err(error) if error.kind() == ErrorKind::Interrupted => continue,
            Err(error) if error.kind() == ErrorKind::WouldBlock => {
                return Ok(ReadStatus::WouldBlock)
            }
            Err(error) => return Err(TransportError::Io(error)),
        }
    }
    Ok(ReadStatus::Complete)
}

/// Write `buffer`, updating `offset` after each successful write.
pub fn write_full<W: Write + ?Sized>(
    writer: &mut W,
    buffer: &[u8],
    offset: &mut usize,
) -> Result<WriteStatus, TransportError> {
    let length = buffer.len();
    if *offset > length {
        return Err(TransportError::InvalidOffset {
            offset: *offset,
            length,
        });
    }
    while *offset < length {
        let remaining = length - *offset;
        let slice = buffer.get(*offset..).ok_or(TransportError::InvalidOffset {
            offset: *offset,
            length,
        })?;
        match writer.write(slice) {
            Ok(0) => return Err(TransportError::Io(io::Error::from(ErrorKind::WriteZero))),
            Ok(count) => advance(offset, count, remaining)?,
            Err(error) if error.kind() == ErrorKind::Interrupted => continue,
            Err(error) if error.kind() == ErrorKind::WouldBlock => {
                return Ok(WriteStatus::WouldBlock)
            }
            Err(error) => return Err(TransportError::Io(error)),
        }
    }
    Ok(WriteStatus::Complete)
}

fn advance(offset: &mut usize, count: usize, remaining: usize) -> Result<(), TransportError> {
    if count <= remaining {
        if let Some(next) = offset.checked_add(count) {
            *offset = next;
            return Ok(());
        }
    }
    Err(TransportError::InvalidTransferCount { count, remaining })
}
