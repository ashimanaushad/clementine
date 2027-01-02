//! Binary representation of protocol v2 messages.
//!
//! This module serializes and deserializes well-formed messages. Session policy,
//! stream handling and comprehensive frame validation are separate work.
use crate::engine::{Error as EngineError, Kind};

pub const MAGIC: [u8; 4] = *b"CLM1";
pub const PROTOCOL_VERSION: u16 = 2;
pub const HEADER_BYTES: usize = 20;
pub const PROTOCOL_MAX_PAYLOAD_BYTES: usize = 1_048_576;
pub const EDIT_FIXED_BYTES: usize = 32;
pub const EDIT_FRAME_MAX_TEXT_BYTES: usize = 1_048_544;
pub const PROTOCOL_MAX_EDIT_TEXT_BYTES: usize = 1_048_528;
pub const WELCOME_FIXED_BYTES: usize = 20;
pub const PROTOCOL_MAX_WELCOME_DOC_BYTES: usize = 1_048_556;
pub const CLIENT_ROSTER_FIXED_BYTES: usize = 4;
pub const CLIENT_ROSTER_ENTRY_BYTES: usize = 8;
pub const PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS: usize =
    (PROTOCOL_MAX_PAYLOAD_BYTES - CLIENT_ROSTER_FIXED_BYTES) / CLIENT_ROSTER_ENTRY_BYTES;
pub const UPDATE_FIXED_BYTES: usize = 48;
pub const SNAPSHOT_FIXED_BYTES: usize = 12;
pub const PROTOCOL_MAX_SNAPSHOT_DOC_BYTES: usize = 1_048_564;
pub const PROTOCOL_MAX_FRAME_BYTES: usize = 1_048_596;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ErrorCode {
    VersionMismatch,
    FrameTooLarge,
    MalformedFrame,
    UnknownType,
    InvalidDirection,
    InvalidState,
    LimitExceeded,
    InternalError,
    InvalidOp,
    StaleRevision,
    Range,
    Utf8,
    Nul,
    Limit,
    RevisionOverflow,
}

impl ErrorCode {
    fn wire(self) -> u16 {
        match self {
            Self::VersionMismatch => 1,
            Self::FrameTooLarge => 2,
            Self::MalformedFrame => 3,
            Self::UnknownType => 4,
            Self::InvalidDirection => 5,
            Self::InvalidState => 6,
            Self::LimitExceeded => 7,
            Self::InternalError => 8,
            Self::InvalidOp => 100,
            Self::StaleRevision => 101,
            Self::Range => 102,
            Self::Utf8 => 103,
            Self::Nul => 104,
            Self::Limit => 105,
            Self::RevisionOverflow => 106,
        }
    }

    fn from_wire(value: u16) -> Result<Self, CodecError> {
        Ok(match value {
            1 => Self::VersionMismatch,
            2 => Self::FrameTooLarge,
            3 => Self::MalformedFrame,
            4 => Self::UnknownType,
            5 => Self::InvalidDirection,
            6 => Self::InvalidState,
            7 => Self::LimitExceeded,
            8 => Self::InternalError,
            100 => Self::InvalidOp,
            101 => Self::StaleRevision,
            102 => Self::Range,
            103 => Self::Utf8,
            104 => Self::Nul,
            105 => Self::Limit,
            106 => Self::RevisionOverflow,
            _ => return Err(CodecError::UnknownValue),
        })
    }
}

impl From<EngineError> for ErrorCode {
    fn from(value: EngineError) -> Self {
        match value {
            EngineError::InvalidOp => Self::InvalidOp,
            EngineError::StaleRevision => Self::StaleRevision,
            EngineError::Range => Self::Range,
            EngineError::Utf8 => Self::Utf8,
            EngineError::Nul => Self::Nul,
            EngineError::Limit => Self::Limit,
            EngineError::RevisionOverflow => Self::RevisionOverflow,
        }
    }
}

impl TryFrom<ErrorCode> for EngineError {
    type Error = CodecError;
    fn try_from(value: ErrorCode) -> Result<Self, Self::Error> {
        Ok(match value {
            ErrorCode::InvalidOp => Self::InvalidOp,
            ErrorCode::StaleRevision => Self::StaleRevision,
            ErrorCode::Range => Self::Range,
            ErrorCode::Utf8 => Self::Utf8,
            ErrorCode::Nul => Self::Nul,
            ErrorCode::Limit => Self::Limit,
            ErrorCode::RevisionOverflow => Self::RevisionOverflow,
            _ => return Err(CodecError::UnknownValue),
        })
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Operation {
    pub kind: Kind,
    pub start: u64,
    pub end: u64,
    pub text: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ClientMessage {
    Hello,
    Edit {
        base_revision: u64,
        operation: Operation,
    },
    Cursor {
        revision: u64,
        position: u64,
    },
    Leave,
    ResyncRequest,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ServerMessage {
    Welcome {
        client_id: u64,
        revision: u64,
        document: String,
    },
    EditOk {
        revision: u64,
        changed: bool,
    },
    EditRejected {
        code: ErrorCode,
        current_revision: u64,
    },
    Update {
        origin_client_id: u64,
        base_revision: u64,
        new_revision: u64,
        operation: Operation,
    },
    Cursor {
        client_id: u64,
        revision: u64,
        position: u64,
    },
    Error {
        code: ErrorCode,
        supported_version: u16,
    },
    ClientLeft {
        client_id: u64,
    },
    ClientRoster {
        client_ids: Vec<u64>,
    },
    ClientJoined {
        client_id: u64,
    },
    Snapshot {
        revision: u64,
        document: String,
    },
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Frame<M> {
    pub request_id: u64,
    pub message: M,
}

/// Errors encountered while representing a message in the wire format.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CodecError {
    Incomplete,
    UnknownValue,
    InvalidText,
    LengthConversion,
    InvalidFormat,
}

fn put_u16(out: &mut Vec<u8>, value: u16) {
    out.extend_from_slice(&value.to_be_bytes());
}
fn put_u32(out: &mut Vec<u8>, value: u32) {
    out.extend_from_slice(&value.to_be_bytes());
}
fn put_u64(out: &mut Vec<u8>, value: u64) {
    out.extend_from_slice(&value.to_be_bytes());
}

fn put_text(out: &mut Vec<u8>, text: &str) -> Result<(), CodecError> {
    let len = u32::try_from(text.len()).map_err(|_| CodecError::LengthConversion)?;
    put_u32(out, len);
    out.extend_from_slice(text.as_bytes());
    Ok(())
}

fn put_operation(out: &mut Vec<u8>, op: &Operation) -> Result<(), CodecError> {
    out.push(match op.kind {
        Kind::Insert => 1,
        Kind::Delete => 2,
        Kind::Replace => 3,
    });
    out.extend_from_slice(&[0, 0, 0]);
    put_u64(out, op.start);
    put_u64(out, op.end);
    put_text(out, &op.text)
}

fn envelope(tag: u16, request_id: u64, body: Vec<u8>) -> Result<Vec<u8>, CodecError> {
    let length = u32::try_from(body.len()).map_err(|_| CodecError::LengthConversion)?;
    let mut out = Vec::new();
    out.extend_from_slice(&MAGIC);
    put_u16(&mut out, PROTOCOL_VERSION);
    put_u16(&mut out, tag);
    put_u64(&mut out, request_id);
    put_u32(&mut out, length);
    out.extend_from_slice(&body);
    Ok(out)
}

pub fn encode_client(frame: &Frame<ClientMessage>) -> Result<Vec<u8>, CodecError> {
    let mut body = Vec::new();
    let tag = match &frame.message {
        ClientMessage::Hello => 1,
        ClientMessage::Edit {
            base_revision,
            operation,
        } => {
            put_u64(&mut body, *base_revision);
            put_operation(&mut body, operation)?;
            3
        }
        ClientMessage::Cursor { revision, position } => {
            put_u64(&mut body, *revision);
            put_u64(&mut body, *position);
            7
        }
        ClientMessage::Leave => 8,
        ClientMessage::ResyncRequest => 11,
    };
    envelope(tag, frame.request_id, body)
}

pub fn encode_server(frame: &Frame<ServerMessage>) -> Result<Vec<u8>, CodecError> {
    if frame.request_id != 0
        && matches!(
            &frame.message,
            ServerMessage::ClientRoster { .. } | ServerMessage::ClientJoined { .. }
        )
    {
        return Err(CodecError::InvalidFormat);
    }
    let mut body = Vec::new();
    let tag = match &frame.message {
        ServerMessage::Welcome {
            client_id,
            revision,
            document,
        } => {
            put_u64(&mut body, *client_id);
            put_u64(&mut body, *revision);
            put_text(&mut body, document)?;
            2
        }
        ServerMessage::EditOk { revision, changed } => {
            put_u64(&mut body, *revision);
            body.push(u8::from(*changed));
            4
        }
        ServerMessage::EditRejected {
            code,
            current_revision,
        } => {
            put_u16(&mut body, code.wire());
            put_u64(&mut body, *current_revision);
            5
        }
        ServerMessage::Update {
            origin_client_id,
            base_revision,
            new_revision,
            operation,
        } => {
            put_u64(&mut body, *origin_client_id);
            put_u64(&mut body, *base_revision);
            put_u64(&mut body, *new_revision);
            put_operation(&mut body, operation)?;
            6
        }
        ServerMessage::Cursor {
            client_id,
            revision,
            position,
        } => {
            put_u64(&mut body, *client_id);
            put_u64(&mut body, *revision);
            put_u64(&mut body, *position);
            7
        }
        ServerMessage::Error {
            code,
            supported_version,
        } => {
            put_u16(&mut body, code.wire());
            put_u16(&mut body, *supported_version);
            9
        }
        ServerMessage::ClientLeft { client_id } => {
            put_u64(&mut body, *client_id);
            10
        }
        ServerMessage::Snapshot { revision, document } => {
            put_u64(&mut body, *revision);
            put_text(&mut body, document)?;
            12
        }
        ServerMessage::ClientRoster { client_ids } => {
            if client_ids.is_empty()
                || client_ids.len() > PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS
                || client_ids.contains(&0)
                || client_ids.windows(2).any(|pair| pair[0] >= pair[1])
            {
                return Err(CodecError::InvalidFormat);
            }
            let count =
                u32::try_from(client_ids.len()).map_err(|_| CodecError::LengthConversion)?;
            put_u32(&mut body, count);
            for id in client_ids {
                put_u64(&mut body, *id);
            }
            13
        }
        ServerMessage::ClientJoined { client_id } => {
            if *client_id == 0 {
                return Err(CodecError::InvalidFormat);
            }
            put_u64(&mut body, *client_id);
            14
        }
    };
    envelope(tag, frame.request_id, body)
}

struct Reader<'a>(&'a [u8]);

impl<'a> Reader<'a> {
    fn take(&mut self, len: usize) -> Result<&'a [u8], CodecError> {
        let head = self.0.get(..len).ok_or(CodecError::Incomplete)?;
        self.0 = self.0.get(len..).ok_or(CodecError::Incomplete)?;
        Ok(head)
    }
    fn u8(&mut self) -> Result<u8, CodecError> {
        self.take(1)?.first().copied().ok_or(CodecError::Incomplete)
    }
    fn u16(&mut self) -> Result<u16, CodecError> {
        Ok(u16::from_be_bytes(
            self.take(2)?
                .try_into()
                .map_err(|_| CodecError::Incomplete)?,
        ))
    }
    fn u32(&mut self) -> Result<u32, CodecError> {
        Ok(u32::from_be_bytes(
            self.take(4)?
                .try_into()
                .map_err(|_| CodecError::Incomplete)?,
        ))
    }
    fn u64(&mut self) -> Result<u64, CodecError> {
        Ok(u64::from_be_bytes(
            self.take(8)?
                .try_into()
                .map_err(|_| CodecError::Incomplete)?,
        ))
    }
    fn text(&mut self) -> Result<String, CodecError> {
        let len = usize::try_from(self.u32()?).map_err(|_| CodecError::LengthConversion)?;
        std::str::from_utf8(self.take(len)?)
            .map(str::to_owned)
            .map_err(|_| CodecError::InvalidText)
    }
    fn operation(&mut self) -> Result<Operation, CodecError> {
        let kind = match self.u8()? {
            1 => Kind::Insert,
            2 => Kind::Delete,
            3 => Kind::Replace,
            _ => return Err(CodecError::UnknownValue),
        };
        if self.take(3)? != [0, 0, 0] {
            return Err(CodecError::InvalidFormat);
        }
        Ok(Operation {
            kind,
            start: self.u64()?,
            end: self.u64()?,
            text: self.text()?,
        })
    }

    fn finish(self) -> Result<(), CodecError> {
        if self.0.is_empty() {
            Ok(())
        } else {
            Err(CodecError::InvalidFormat)
        }
    }
}

fn open(bytes: &[u8]) -> Result<(u16, u64, Reader<'_>), CodecError> {
    let mut r = Reader(bytes);
    if r.take(4)? != MAGIC || r.u16()? != PROTOCOL_VERSION {
        return Err(CodecError::InvalidFormat);
    }
    let tag = r.u16()?;
    let request_id = r.u64()?;
    let len = usize::try_from(r.u32()?).map_err(|_| CodecError::LengthConversion)?;
    let body = r.take(len)?;
    if !r.0.is_empty() {
        return Err(CodecError::InvalidFormat);
    }
    Ok((tag, request_id, Reader(body)))
}

pub fn decode_client(bytes: &[u8]) -> Result<Frame<ClientMessage>, CodecError> {
    let (tag, request_id, mut r) = open(bytes)?;
    if request_id == 0 {
        return Err(CodecError::InvalidFormat);
    }
    let message = match tag {
        1 => ClientMessage::Hello,
        3 => ClientMessage::Edit {
            base_revision: r.u64()?,
            operation: r.operation()?,
        },
        7 => ClientMessage::Cursor {
            revision: r.u64()?,
            position: r.u64()?,
        },
        8 => ClientMessage::Leave,
        11 => ClientMessage::ResyncRequest,
        _ => return Err(CodecError::UnknownValue),
    };
    r.finish()?;
    Ok(Frame {
        request_id,
        message,
    })
}

pub fn decode_server(bytes: &[u8]) -> Result<Frame<ServerMessage>, CodecError> {
    let (tag, request_id, mut r) = open(bytes)?;
    let message = match tag {
        2 => ServerMessage::Welcome {
            client_id: r.u64()?,
            revision: r.u64()?,
            document: r.text()?,
        },
        4 => ServerMessage::EditOk {
            revision: r.u64()?,
            changed: match r.u8()? {
                0 => false,
                1 => true,
                _ => return Err(CodecError::UnknownValue),
            },
        },
        5 => ServerMessage::EditRejected {
            code: ErrorCode::from_wire(r.u16()?)?,
            current_revision: r.u64()?,
        },
        6 => ServerMessage::Update {
            origin_client_id: r.u64()?,
            base_revision: r.u64()?,
            new_revision: r.u64()?,
            operation: r.operation()?,
        },
        7 => ServerMessage::Cursor {
            client_id: r.u64()?,
            revision: r.u64()?,
            position: r.u64()?,
        },
        9 => ServerMessage::Error {
            code: ErrorCode::from_wire(r.u16()?)?,
            supported_version: r.u16()?,
        },
        10 => ServerMessage::ClientLeft {
            client_id: r.u64()?,
        },
        12 => ServerMessage::Snapshot {
            revision: r.u64()?,
            document: r.text()?,
        },
        13 => {
            if request_id != 0 {
                return Err(CodecError::InvalidFormat);
            }
            let count = usize::try_from(r.u32()?).map_err(|_| CodecError::LengthConversion)?;
            let expected_bytes = count
                .checked_mul(CLIENT_ROSTER_ENTRY_BYTES)
                .ok_or(CodecError::InvalidFormat)?;
            if count == 0
                || count > PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS
                || r.0.len() != expected_bytes
            {
                return Err(CodecError::InvalidFormat);
            }
            let mut client_ids = Vec::with_capacity(count);
            for _ in 0..count {
                let id = r.u64()?;
                if id == 0 || client_ids.last().is_some_and(|previous| *previous >= id) {
                    return Err(CodecError::InvalidFormat);
                }
                client_ids.push(id);
            }
            ServerMessage::ClientRoster { client_ids }
        }
        14 => {
            if request_id != 0 {
                return Err(CodecError::InvalidFormat);
            }
            let client_id = r.u64()?;
            if client_id == 0 {
                return Err(CodecError::InvalidFormat);
            }
            ServerMessage::ClientJoined { client_id }
        }
        _ => return Err(CodecError::UnknownValue),
    };
    r.finish()?;
    Ok(Frame {
        request_id,
        message,
    })
}
/// Direction of a stream of complete protocol messages.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Direction {
    ClientToServer,
    ServerToClient,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum DecodedFrame {
    Client(Frame<ClientMessage>),
    Server(Frame<ServerMessage>),
}

/// Incrementally decodes a stream of known-valid frames in memory.
///
/// Feed arbitrary chunks with `push`, then call `finish` at EOF. Discard the
/// decoder after an error. This is a serialization utility for trusted input;
/// it does not implement the protocol's full validation or session policy.
#[derive(Debug)]
pub struct FrameDecoder {
    direction: Direction,
    pending: Vec<u8>,
    frame_len: Option<usize>,
}

impl FrameDecoder {
    pub fn new(direction: Direction) -> Self {
        Self {
            direction,
            pending: Vec::new(),
            frame_len: None,
        }
    }

    pub fn push(&mut self, mut input: &[u8]) -> Result<Vec<DecodedFrame>, CodecError> {
        let mut frames = Vec::new();
        loop {
            let target = self.frame_len.unwrap_or(HEADER_BYTES);
            let remaining = target
                .checked_sub(self.pending.len())
                .ok_or(CodecError::InvalidFormat)?;
            let count = remaining.min(input.len());
            let part = input.get(..count).ok_or(CodecError::Incomplete)?;
            self.pending.extend_from_slice(part);
            input = input.get(count..).ok_or(CodecError::Incomplete)?;

            if self.pending.len() < target {
                break;
            }

            if self.frame_len.is_none() {
                let mut header = Reader(&self.pending);
                header.take(16)?;
                let body_len =
                    usize::try_from(header.u32()?).map_err(|_| CodecError::LengthConversion)?;
                self.frame_len = Some(
                    HEADER_BYTES
                        .checked_add(body_len)
                        .ok_or(CodecError::LengthConversion)?,
                );
                continue;
            }

            let frame = match self.direction {
                Direction::ClientToServer => DecodedFrame::Client(decode_client(&self.pending)?),
                Direction::ServerToClient => DecodedFrame::Server(decode_server(&self.pending)?),
            };
            frames.push(frame);
            self.pending.clear();
            self.frame_len = None;
            if input.is_empty() {
                break;
            }
        }
        Ok(frames)
    }

    /// Report whether EOF falls between frames.
    pub fn finish(self) -> Result<(), CodecError> {
        if self.pending.is_empty() {
            Ok(())
        } else {
            Err(CodecError::Incomplete)
        }
    }
}
