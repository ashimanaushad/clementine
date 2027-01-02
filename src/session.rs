//! Document synchronization state for a single-threaded session.

use std::collections::BTreeSet;

use crate::engine::{Document, Edit, Error as EditError};
use crate::protocol::{
    ClientMessage, Direction, ErrorCode, Frame, ServerMessage, PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS,
    PROTOCOL_MAX_EDIT_TEXT_BYTES, PROTOCOL_MAX_SNAPSHOT_DOC_BYTES, PROTOCOL_MAX_WELCOME_DOC_BYTES,
};

/// Destination of a session message.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Audience {
    Client(u64),
    Joined,
    PeersOf(u64),
}

/// A message and its intended recipients.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Delivery {
    pub audience: Audience,
    pub frame: Frame<ServerMessage>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SessionError {
    ClientIdExhausted,
    DocumentTooLarge,
    RosterTooLarge,
    UnknownClient,
    AlreadyJoined,
}

/// Owns the authoritative document and the IDs of joined clients.
#[derive(Debug)]
pub struct Session {
    document: Document,
    clients: BTreeSet<u64>,
    next_id: Option<u64>,
}

impl Default for Session {
    fn default() -> Self {
        Self::new(Document::new())
    }
}

impl Session {
    pub fn new(document: Document) -> Self {
        Self {
            document,
            clients: BTreeSet::new(),
            next_id: Some(1),
        }
    }

    pub fn document(&self) -> &Document {
        &self.document
    }

    fn prepare_join(&self, request_id: u64) -> Result<PendingRegistration, SessionError> {
        if self.document.len() > PROTOCOL_MAX_WELCOME_DOC_BYTES {
            return Err(SessionError::DocumentTooLarge);
        }
        let roster_count = self
            .clients
            .len()
            .checked_add(1)
            .ok_or(SessionError::RosterTooLarge)?;
        if roster_count > PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS {
            return Err(SessionError::RosterTooLarge);
        }
        let id = self.next_id.ok_or(SessionError::ClientIdExhausted)?;
        let welcome = Self::reply(
            id,
            request_id,
            ServerMessage::Welcome {
                client_id: id,
                revision: self.document.revision(),
                document: self.document.serialize(),
            },
        );
        let mut client_ids: Vec<_> = self.clients.iter().copied().collect();
        client_ids.push(id);
        Ok(PendingRegistration {
            client_id: id,
            welcome,
            roster: Self::reply(id, 0, ServerMessage::ClientRoster { client_ids }),
        })
    }

    pub fn join(&mut self, request_id: u64) -> Result<(u64, Vec<Delivery>), SessionError> {
        let registration = self.prepare_join(request_id)?;
        let id = registration.client_id;
        let joined = self.commit_join(id)?;
        Ok((id, vec![registration.welcome, registration.roster, joined]))
    }

    fn commit_join(&mut self, id: u64) -> Result<Delivery, SessionError> {
        if self.next_id != Some(id) {
            return Err(SessionError::ClientIdExhausted);
        }
        let roster_count = self
            .clients
            .len()
            .checked_add(1)
            .ok_or(SessionError::RosterTooLarge)?;
        if roster_count > PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS {
            return Err(SessionError::RosterTooLarge);
        }
        self.clients.insert(id);
        self.next_id = id.checked_add(1);
        Ok(Delivery {
            audience: Audience::PeersOf(id),
            frame: Frame {
                request_id: 0,
                message: ServerMessage::ClientJoined { client_id: id },
            },
        })
    }

    pub fn leave(&mut self, id: u64) -> Option<Delivery> {
        self.clients.remove(&id).then_some(Delivery {
            audience: Audience::Joined,
            frame: Frame {
                request_id: 0,
                message: ServerMessage::ClientLeft { client_id: id },
            },
        })
    }

    pub fn dispatch(
        &mut self,
        id: u64,
        frame: Frame<ClientMessage>,
    ) -> Result<Vec<Delivery>, SessionError> {
        if !self.clients.contains(&id) {
            return Err(SessionError::UnknownClient);
        }
        let request_id = frame.request_id;
        let mut deliveries = Vec::new();
        match frame.message {
            ClientMessage::Hello => return Err(SessionError::AlreadyJoined),
            ClientMessage::Leave => {
                deliveries.extend(self.leave(id));
            }
            ClientMessage::ResyncRequest => {
                if self.document.len() > PROTOCOL_MAX_SNAPSHOT_DOC_BYTES {
                    deliveries.push(Self::reply(
                        id,
                        0,
                        ServerMessage::Error {
                            code: ErrorCode::LimitExceeded,
                            supported_version: crate::protocol::PROTOCOL_VERSION,
                        },
                    ));
                } else {
                    deliveries.push(Self::reply(
                        id,
                        request_id,
                        ServerMessage::Snapshot {
                            revision: self.document.revision(),
                            document: self.document.serialize(),
                        },
                    ));
                }
            }
            ClientMessage::Cursor { revision, position } => {
                let valid = revision == self.document.revision()
                    && usize::try_from(position)
                        .ok()
                        .is_some_and(|pos| self.document.serialize().is_char_boundary(pos));
                if valid {
                    deliveries.push(Delivery {
                        audience: Audience::PeersOf(id),
                        frame: Frame {
                            request_id: 0,
                            message: ServerMessage::Cursor {
                                client_id: id,
                                revision,
                                position,
                            },
                        },
                    });
                }
            }
            ClientMessage::Edit {
                base_revision,
                operation,
            } => {
                let result = if operation.text.len() > PROTOCOL_MAX_EDIT_TEXT_BYTES {
                    Err(EditError::Limit)
                } else if let (Ok(start), Ok(end)) = (
                    usize::try_from(operation.start),
                    usize::try_from(operation.end),
                ) {
                    self.document.apply(&Edit {
                        kind: operation.kind,
                        start,
                        end,
                        payload: operation.text.as_bytes(),
                        client_id: id,
                        request_id,
                        base_revision,
                    })
                } else {
                    Err(EditError::Range)
                };
                match result {
                    Ok(accepted) => {
                        deliveries.push(Self::reply(
                            id,
                            request_id,
                            ServerMessage::EditOk {
                                revision: accepted.new_revision,
                                changed: accepted.changed,
                            },
                        ));
                        if accepted.changed {
                            deliveries.push(Delivery {
                                audience: Audience::Joined,
                                frame: Frame {
                                    request_id: 0,
                                    message: ServerMessage::Update {
                                        origin_client_id: id,
                                        base_revision,
                                        new_revision: accepted.new_revision,
                                        operation,
                                    },
                                },
                            });
                        }
                    }
                    Err(error) => deliveries.push(Self::reply(
                        id,
                        request_id,
                        ServerMessage::EditRejected {
                            code: error.into(),
                            current_revision: self.document.revision(),
                        },
                    )),
                }
            }
        }
        Ok(deliveries)
    }

    fn reply(id: u64, request_id: u64, message: ServerMessage) -> Delivery {
        Delivery {
            audience: Audience::Client(id),
            frame: Frame {
                request_id,
                message,
            },
        }
    }
}

#[derive(Debug)]
struct PendingRegistration {
    client_id: u64,
    welcome: Delivery,
    roster: Delivery,
}

use std::collections::VecDeque;
use std::io::{self, ErrorKind};
use std::os::unix::fs::MetadataExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

use crate::protocol::{
    decode_client, decode_server, encode_client, encode_server, CodecError, HEADER_BYTES,
    PROTOCOL_MAX_PAYLOAD_BYTES, PROTOCOL_VERSION,
};
use crate::socket::SocketGuard;
use crate::transport::{read_full, write_full, ReadStatus, TransportError, WriteStatus};

/// Errors from the socket session API.
#[derive(Debug)]
pub enum SessionIoError {
    Io(io::Error),
    Transport(TransportError),
    Codec(CodecError),
    Session(SessionError),
    Protocol(ErrorCode),
    UnexpectedMessage,
}

impl From<io::Error> for SessionIoError {
    fn from(error: io::Error) -> Self {
        Self::Io(error)
    }
}
impl From<TransportError> for SessionIoError {
    fn from(error: TransportError) -> Self {
        Self::Transport(error)
    }
}
impl From<CodecError> for SessionIoError {
    fn from(error: CodecError) -> Self {
        Self::Codec(error)
    }
}
impl From<SessionError> for SessionIoError {
    fn from(error: SessionError) -> Self {
        Self::Session(error)
    }
}

#[derive(Debug)]
struct FrameReader {
    direction: Direction,
    header: [u8; HEADER_BYTES],
    header_offset: usize,
    frame: Option<Vec<u8>>,
    body_offset: usize,
}

impl FrameReader {
    fn new(direction: Direction) -> Self {
        Self {
            direction,
            header: [0; HEADER_BYTES],
            header_offset: 0,
            frame: None,
            body_offset: 0,
        }
    }

    /// Read one frame, retaining partial transfers on nonblocking streams.
    fn read(&mut self, stream: &mut UnixStream) -> Result<Option<Vec<u8>>, SessionIoError> {
        if self.frame.is_none() {
            match read_full(stream, &mut self.header, &mut self.header_offset)? {
                ReadStatus::WouldBlock => return Ok(None),
                ReadStatus::Eof => return Err(io::Error::from(ErrorKind::UnexpectedEof).into()),
                ReadStatus::Complete => {}
            }
            // Validate the envelope before waiting for the declared body.
            if self.header[..4] != crate::protocol::MAGIC {
                return Err(CodecError::InvalidFormat.into());
            }
            let version = u16::from_be_bytes(self.header[4..6].try_into().unwrap());
            if version != PROTOCOL_VERSION {
                return Err(SessionIoError::Protocol(ErrorCode::VersionMismatch));
            }
            let length = u32::from_be_bytes(self.header[16..20].try_into().unwrap());
            let length = usize::try_from(length).map_err(|_| CodecError::LengthConversion)?;
            if length > PROTOCOL_MAX_PAYLOAD_BYTES {
                return Err(SessionIoError::Protocol(ErrorCode::FrameTooLarge));
            }
            let tag = u16::from_be_bytes(self.header[6..8].try_into().unwrap());
            if !(1..=14).contains(&tag) {
                return Err(SessionIoError::Protocol(ErrorCode::UnknownType));
            }
            let valid_direction = match self.direction {
                Direction::ClientToServer => matches!(tag, 1 | 3 | 7 | 8 | 11),
                Direction::ServerToClient => {
                    matches!(tag, 2 | 4 | 5 | 6 | 7 | 9 | 10 | 12 | 13 | 14)
                }
            };
            if !valid_direction {
                return Err(SessionIoError::Protocol(ErrorCode::InvalidDirection));
            }
            let mut frame = Vec::with_capacity(HEADER_BYTES + length);
            frame.extend_from_slice(&self.header);
            frame.resize(HEADER_BYTES + length, 0);
            self.frame = Some(frame);
        }
        let frame = self.frame.as_mut().unwrap();
        match read_full(stream, &mut frame[HEADER_BYTES..], &mut self.body_offset)? {
            ReadStatus::WouldBlock => Ok(None),
            ReadStatus::Eof => Err(io::Error::from(ErrorKind::UnexpectedEof).into()),
            ReadStatus::Complete => {
                self.header_offset = 0;
                self.body_offset = 0;
                Ok(self.frame.take())
            }
        }
    }
}

#[derive(Debug)]
struct OutFrame {
    bytes: Vec<u8>,
    offset: usize,
}

#[derive(Debug)]
struct Connection {
    stream: UnixStream,
    reader: FrameReader,
    outgoing: VecDeque<OutFrame>,
    pending_events: VecDeque<OutFrame>,
    client_id: Option<u64>,
    pending_registration: Option<u64>,
    deferred_remove: bool,
    closing: bool,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct SocketIdentity {
    device: u64,
    inode: u64,
}

impl SocketIdentity {
    fn at_path(path: &Path) -> io::Result<Self> {
        let metadata = std::fs::symlink_metadata(path)?;
        Ok(Self {
            device: metadata.dev(),
            inode: metadata.ino(),
        })
    }
}

/// Remove a socket path only while it still names the socket created by this
/// server. A replacement path belongs to its current owner.
fn remove_owned_socket(path: &Path, identity: SocketIdentity) -> io::Result<()> {
    match SocketIdentity::at_path(path) {
        Ok(current) if current == identity => std::fs::remove_file(path),
        Ok(_) => Ok(()),
        Err(error) if error.kind() == ErrorKind::NotFound => Ok(()),
        Err(error) => Err(error),
    }
}

impl Connection {
    fn queue(&mut self, frame: &Frame<ServerMessage>) -> Result<(), CodecError> {
        self.outgoing.push_back(OutFrame {
            bytes: encode_server(frame)?,
            offset: 0,
        });
        Ok(())
    }

    fn stage_registration(&mut self, registration: &PendingRegistration) -> Result<(), CodecError> {
        let welcome = encode_server(&registration.welcome.frame)?;
        let roster = encode_server(&registration.roster.frame)?;
        self.outgoing.extend([
            OutFrame {
                bytes: welcome,
                offset: 0,
            },
            OutFrame {
                bytes: roster,
                offset: 0,
            },
        ]);
        self.pending_registration = Some(registration.client_id);
        Ok(())
    }

    fn finish_registration(
        &mut self,
        session: &mut Session,
    ) -> Result<Option<Delivery>, SessionError> {
        let Some(id) = self.pending_registration else {
            return Ok(None);
        };
        if !self.outgoing.is_empty() {
            return Ok(None);
        }
        let joined = session.commit_join(id)?;
        self.pending_registration = None;
        self.client_id = Some(id);
        self.outgoing.append(&mut self.pending_events);
        Ok(Some(joined))
    }

    fn fatal(&mut self, code: ErrorCode) {
        let _ = self.queue(&Frame {
            request_id: 0,
            message: ServerMessage::Error {
                code,
                supported_version: PROTOCOL_VERSION,
            },
        });
        self.closing = true;
    }

    fn flush(&mut self) -> Result<bool, TransportError> {
        flush_outgoing(&mut self.outgoing, &mut self.stream, 16)
    }
}

fn flush_outgoing<W: std::io::Write>(
    outgoing: &mut VecDeque<OutFrame>,
    writer: &mut W,
    frame_limit: usize,
) -> Result<bool, TransportError> {
    let mut progress = false;
    // Bound each turn so a busy connection cannot delay the stop check.
    for _ in 0..frame_limit {
        let Some(frame) = outgoing.front_mut() else {
            break;
        };
        let before = frame.offset;
        let status = write_full(writer, &frame.bytes, &mut frame.offset)?;
        progress |= before != frame.offset;
        if status == WriteStatus::WouldBlock {
            break;
        }
        outgoing.pop_front();
    }
    Ok(progress)
}

/// Single-threaded Unix socket session. The caller drives it with `step` or
/// `run_until`. Binding never removes an existing path.
#[derive(Debug)]
pub struct SessionServer {
    listener: Option<SocketGuard>,
    path: Option<PathBuf>,
    socket_identity: SocketIdentity,
    session: Session,
    connections: Vec<Connection>,
}

impl SessionServer {
    pub fn bind(path: impl AsRef<Path>, document: Document) -> Result<Self, SessionIoError> {
        let path = path.as_ref().to_path_buf();
        let listener = UnixListener::bind(&path)?;
        let socket_identity = match SocketIdentity::at_path(&path) {
            Ok(identity) => identity,
            Err(error) => {
                drop(listener);
                return Err(error.into());
            }
        };
        // Session sockets are local capabilities; keep access private to the
        // user who created the session.
        if let Err(error) =
            std::fs::set_permissions(&path, std::os::unix::fs::PermissionsExt::from_mode(0o600))
        {
            drop(listener);
            let _ = remove_owned_socket(&path, socket_identity);
            return Err(error.into());
        }
        if let Err(error) = listener.set_nonblocking(true) {
            drop(listener);
            let _ = remove_owned_socket(&path, socket_identity);
            return Err(error.into());
        }
        Ok(Self {
            listener: Some(SocketGuard::new(listener)),
            path: Some(path),
            socket_identity,
            session: Session::new(document),
            connections: Vec::new(),
        })
    }

    pub fn document(&self) -> &Document {
        self.session.document()
    }

    fn deliver(&mut self, delivery: Delivery) {
        for connection in &mut self.connections {
            if connection.closing {
                continue;
            }
            let pending_id = connection.pending_registration;
            let Some(id) = connection.client_id.or(pending_id) else {
                continue;
            };
            let matches = match delivery.audience {
                Audience::Client(target) => id == target,
                Audience::Joined => true,
                Audience::PeersOf(sender) => id != sender,
            };
            if matches {
                let is_error = matches!(&delivery.frame.message, ServerMessage::Error { .. });
                if pending_id.is_some() {
                    match encode_server(&delivery.frame) {
                        Ok(bytes) => connection
                            .pending_events
                            .push_back(OutFrame { bytes, offset: 0 }),
                        Err(_) => connection.closing = true,
                    }
                } else if connection.queue(&delivery.frame).is_err() {
                    connection.closing = true;
                }
                if is_error {
                    connection.closing = true;
                }
            }
        }
    }

    fn remove(&mut self, index: usize) {
        let connection = self.connections.remove(index);
        if let Some(id) = connection.client_id {
            if let Some(delivery) = self.session.leave(id) {
                self.deliver(delivery);
            }
        }
    }

    /// Perform a bounded turn without waiting for any client.
    pub fn step(&mut self) -> Result<bool, SessionIoError> {
        self.step_with_stop(None)
    }

    fn step_with_stop(&mut self, stop: Option<&AtomicBool>) -> Result<bool, SessionIoError> {
        let stopping = || stop.is_some_and(|flag| flag.load(Ordering::Relaxed));
        let Some(listener) = self.listener.as_ref() else {
            return Ok(false);
        };
        let mut progress = false;
        for _ in 0..64 {
            if stopping() {
                return Ok(progress);
            }
            match listener.listener().accept() {
                Ok((stream, _)) => {
                    stream.set_nonblocking(true)?;
                    self.connections.push(Connection {
                        stream,
                        reader: FrameReader::new(Direction::ClientToServer),
                        outgoing: VecDeque::new(),
                        pending_events: VecDeque::new(),
                        client_id: None,
                        pending_registration: None,
                        deferred_remove: false,
                        closing: false,
                    });
                    progress = true;
                }
                Err(error) if error.kind() == ErrorKind::WouldBlock => break,
                Err(error) if error.kind() == ErrorKind::Interrupted => continue,
                Err(error) => return Err(error.into()),
            }
        }

        progress |= self.remove_deferred();
        let mut index = 0;
        while index < self.connections.len() {
            if stopping() {
                return Ok(progress);
            }
            if self.connections[index].deferred_remove {
                if self.has_pending_registration() {
                    index += 1;
                    continue;
                }
                progress |= self.remove_deferred();
                index = 0;
                continue;
            }
            let registration_is_pending = self.has_pending_registration();
            if registration_is_pending
                && self.connections[index].client_id.is_none()
                && self.connections[index].pending_registration.is_none()
            {
                // Serialize staged joins so each roster has one stable
                // membership snapshot, while established clients keep running.
                index += 1;
                continue;
            }
            let mut remove = false;
            if self.connections[index].pending_registration.is_some() {
                match self.connections[index].flush() {
                    Ok(wrote) => progress |= wrote,
                    Err(_) => remove = true,
                }
                if !remove && self.connections[index].outgoing.is_empty() {
                    match self.connections[index].finish_registration(&mut self.session) {
                        Ok(Some(delivery)) => {
                            self.deliver(delivery);
                            progress = true;
                        }
                        Ok(None) => {}
                        Err(_) => remove = true,
                    }
                }
                if remove {
                    self.remove(index);
                    progress = true;
                    progress |= self.remove_deferred();
                    index = 0;
                    continue;
                }
                if self.connections[index].pending_registration.is_some() {
                    index += 1;
                    continue;
                }
                // Applying departures before another HELLO keeps the next
                // roster and presence events in the same membership order.
                if self.remove_deferred() {
                    progress = true;
                    index = 0;
                    continue;
                }
            }
            for _ in 0..16 {
                if stopping() {
                    return Ok(progress);
                }
                if self.connections[index].closing {
                    break;
                }
                let connection = &mut self.connections[index];
                let bytes = match connection.reader.read(&mut connection.stream) {
                    Ok(Some(bytes)) => bytes,
                    Ok(None) => break,
                    Err(SessionIoError::Protocol(code)) => {
                        self.connections[index].fatal(code);
                        break;
                    }
                    Err(_) => {
                        remove = true;
                        break;
                    }
                };
                progress = true;
                let frame = match decode_client(&bytes) {
                    Ok(frame) => frame,
                    Err(_) => {
                        self.connections[index].fatal(ErrorCode::MalformedFrame);
                        break;
                    }
                };
                match (self.connections[index].client_id, frame.message) {
                    (None, ClientMessage::Hello) => {
                        match self.session.prepare_join(frame.request_id) {
                            Ok(registration) => {
                                if self.connections[index]
                                    .stage_registration(&registration)
                                    .is_err()
                                {
                                    remove = true;
                                    break;
                                }
                                break;
                            }
                            Err(_) => {
                                self.connections[index].fatal(ErrorCode::LimitExceeded);
                                break;
                            }
                        }
                    }
                    (None, _) | (Some(_), ClientMessage::Hello) => {
                        self.connections[index].fatal(ErrorCode::InvalidState);
                        break;
                    }
                    (Some(_), ClientMessage::Leave) => {
                        remove = true;
                        break;
                    }
                    (Some(id), message) => {
                        let deliveries = self.session.dispatch(
                            id,
                            Frame {
                                request_id: frame.request_id,
                                message,
                            },
                        )?;
                        for delivery in deliveries {
                            self.deliver(delivery);
                        }
                    }
                }
            }
            if stopping() {
                return Ok(progress);
            }
            if !remove {
                match self.connections[index].flush() {
                    Ok(wrote) => progress |= wrote,
                    Err(_) => remove = true,
                }
                if self.connections[index].closing && self.connections[index].outgoing.is_empty() {
                    remove = true;
                }
            }
            if !remove && self.connections[index].pending_registration.is_some() {
                match self.connections[index].finish_registration(&mut self.session) {
                    Ok(Some(delivery)) => {
                        self.deliver(delivery);
                        progress = true;
                    }
                    Ok(None) => {}
                    Err(_) => remove = true,
                }
            }
            if !remove && self.connections[index].pending_registration.is_some() {
                index += 1;
                continue;
            }
            if remove {
                if self.connections[index].client_id.is_some() && self.has_pending_registration() {
                    self.connections[index].deferred_remove = true;
                    self.connections[index].closing = true;
                    index += 1;
                } else {
                    self.remove(index);
                    progress = true;
                    progress |= self.remove_deferred();
                    index = 0;
                }
            } else {
                if self.remove_deferred() {
                    progress = true;
                    index = 0;
                    continue;
                }
                index += 1;
            }
        }
        Ok(progress)
    }

    fn has_pending_registration(&self) -> bool {
        self.connections
            .iter()
            .any(|connection| connection.pending_registration.is_some())
    }

    fn remove_deferred(&mut self) -> bool {
        if self.has_pending_registration() {
            return false;
        }
        let mut removed = false;
        while let Some(index) = self
            .connections
            .iter()
            .position(|connection| connection.deferred_remove)
        {
            self.remove(index);
            removed = true;
        }
        removed
    }

    /// Stop accepting clients, close all connections, and remove the socket.
    /// Pending replies are discarded so shutdown never waits for a reader.
    /// Calling this more than once is safe.
    pub fn shutdown(&mut self) -> Result<(), SessionIoError> {
        self.listener.take();
        for connection in self.connections.drain(..) {
            if let Some(id) = connection.client_id {
                self.session.leave(id);
            }
        }
        if let Some(path) = self.path.as_ref() {
            remove_owned_socket(path, self.socket_identity)?;
            self.path = None;
        }
        Ok(())
    }

    /// Run until stopped, then close the session even if a turn failed.
    pub fn run_until(&mut self, stop: &AtomicBool) -> Result<(), SessionIoError> {
        let result = (|| {
            while self.listener.is_some() && !stop.load(Ordering::Relaxed) {
                if !self.step_with_stop(Some(stop))? {
                    std::thread::sleep(Duration::from_millis(2));
                }
            }
            Ok(())
        })();
        let shutdown = self.shutdown();
        result.and(shutdown)
    }
}

impl Drop for SessionServer {
    fn drop(&mut self) {
        let _ = self.shutdown();
    }
}

/// Blocking client for session requests. Set timeouts on the stream when
/// driving it from tests or applications with bounded waits.
#[derive(Debug)]
pub struct SessionClient {
    stream: UnixStream,
    reader: FrameReader,
    client_ids: Vec<u64>,
}

impl SessionClient {
    pub fn connect(path: impl AsRef<Path>) -> Result<Self, SessionIoError> {
        Ok(Self {
            stream: UnixStream::connect(path)?,
            reader: FrameReader::new(Direction::ServerToClient),
            client_ids: Vec::new(),
        })
    }

    pub fn set_read_timeout(&self, timeout: Option<Duration>) -> Result<(), SessionIoError> {
        Ok(self.stream.set_read_timeout(timeout)?)
    }

    pub fn send(&mut self, frame: Frame<ClientMessage>) -> Result<(), SessionIoError> {
        let bytes = encode_client(&frame)?;
        let mut offset = 0;
        match write_full(&mut self.stream, &bytes, &mut offset)? {
            WriteStatus::Complete => Ok(()),
            WriteStatus::WouldBlock => Err(io::Error::from(ErrorKind::WouldBlock).into()),
        }
    }

    pub fn hello(&mut self, request_id: u64) -> Result<(u64, u64, String), SessionIoError> {
        self.send(Frame {
            request_id,
            message: ClientMessage::Hello,
        })?;
        match self.read_next()? {
            Some(Frame {
                request_id: response_id,
                message:
                    ServerMessage::Welcome {
                        client_id,
                        revision,
                        document,
                    },
            }) if response_id == request_id => match self.read_next()? {
                Some(Frame {
                    request_id: 0,
                    message: ServerMessage::ClientRoster { client_ids },
                }) if client_ids.binary_search(&client_id).is_ok() => {
                    self.client_ids = client_ids;
                    Ok((client_id, revision, document))
                }
                _ => Err(SessionIoError::UnexpectedMessage),
            },
            _ => Err(SessionIoError::UnexpectedMessage),
        }
    }

    /// Return the most recently observed active client IDs, including this client.
    pub fn client_ids(&self) -> &[u64] {
        &self.client_ids
    }

    pub fn send_edit(
        &mut self,
        request_id: u64,
        base_revision: u64,
        operation: crate::protocol::Operation,
    ) -> Result<(), SessionIoError> {
        self.send(Frame {
            request_id,
            message: ClientMessage::Edit {
                base_revision,
                operation,
            },
        })
    }

    pub fn send_cursor(
        &mut self,
        request_id: u64,
        revision: u64,
        position: u64,
    ) -> Result<(), SessionIoError> {
        self.send(Frame {
            request_id,
            message: ClientMessage::Cursor { revision, position },
        })
    }

    pub fn send_resync(&mut self, request_id: u64) -> Result<(), SessionIoError> {
        self.send(Frame {
            request_id,
            message: ClientMessage::ResyncRequest,
        })
    }

    pub fn send_leave(&mut self, request_id: u64) -> Result<(), SessionIoError> {
        self.send(Frame {
            request_id,
            message: ClientMessage::Leave,
        })
    }

    pub fn read_next(&mut self) -> Result<Option<Frame<ServerMessage>>, SessionIoError> {
        match self.reader.read(&mut self.stream) {
            Ok(Some(bytes)) => {
                let frame = decode_server(&bytes)?;
                match &frame.message {
                    ServerMessage::ClientJoined { client_id } => {
                        if let Err(index) = self.client_ids.binary_search(client_id) {
                            self.client_ids.insert(index, *client_id);
                        }
                    }
                    ServerMessage::ClientLeft { client_id } => {
                        if let Ok(index) = self.client_ids.binary_search(client_id) {
                            self.client_ids.remove(index);
                        }
                    }
                    ServerMessage::ClientRoster { client_ids } => {
                        self.client_ids.clone_from(client_ids);
                    }
                    _ => {}
                }
                Ok(Some(frame))
            }
            Ok(None) => Err(io::Error::from(ErrorKind::WouldBlock).into()),
            Err(SessionIoError::Transport(TransportError::Io(error)))
                if error.kind() == ErrorKind::UnexpectedEof && self.reader.header_offset == 0 =>
            {
                Ok(None)
            }
            Err(SessionIoError::Io(error))
                if error.kind() == ErrorKind::UnexpectedEof && self.reader.header_offset == 0 =>
            {
                Ok(None)
            }
            Err(error) => Err(error),
        }
    }
}

#[cfg(test)]
mod lifecycle_tests {
    use super::*;

    #[test]
    fn join_rejects_roster_overflow_without_consuming_an_id() {
        let session = Session {
            clients: (1..=PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS as u64).collect(),
            next_id: Some(PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS as u64 + 1),
            ..Session::default()
        };

        assert!(matches!(
            session.prepare_join(7),
            Err(SessionError::RosterTooLarge)
        ));
        assert_eq!(session.clients.len(), PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS);
        assert_eq!(
            session.next_id,
            Some(PROTOCOL_MAX_CLIENT_ROSTER_CLIENTS as u64 + 1)
        );
    }

    fn failed_registration_send(fail_roster: bool) {
        let mut session = Session::default();
        let (existing_id, _) = session.join(1).unwrap();
        assert_eq!(existing_id, 1);
        let registration = session.prepare_join(2).unwrap();
        assert_eq!(registration.client_id, 2);

        let (stream, _peer) = UnixStream::pair().unwrap();
        let mut connection = Connection {
            stream,
            reader: FrameReader::new(Direction::ClientToServer),
            outgoing: VecDeque::new(),
            pending_events: VecDeque::new(),
            client_id: None,
            pending_registration: None,
            deferred_remove: false,
            closing: false,
        };
        connection.stage_registration(&registration).unwrap();
        let mut writer = FailingWriter {
            fail_on_call: usize::from(fail_roster),
            calls: 0,
        };

        if fail_roster {
            // The first flush sends WELCOME only. The next write fails while
            // sending CLIENT_ROSTER.
            assert!(flush_outgoing(&mut connection.outgoing, &mut writer, 1).unwrap());
            assert_eq!(connection.outgoing.len(), 1);
        }

        assert!(flush_outgoing(&mut connection.outgoing, &mut writer, 1).is_err());
        assert!(connection
            .finish_registration(&mut session)
            .unwrap()
            .is_none());
        assert_eq!(connection.client_id, None);
        assert_eq!(connection.pending_registration, Some(2));
        assert_eq!(session.clients, BTreeSet::from([1]));
        assert_eq!(session.next_id, Some(2));
        assert!(session.leave(2).is_none());

        // The failed staged ID remains available, and no join delivery was
        // produced because finish_registration never committed the session.
        let retry = session.prepare_join(3).unwrap();
        assert_eq!(retry.client_id, 2);
    }

    #[test]
    fn failed_welcome_send_does_not_register_or_emit_presence() {
        failed_registration_send(false);
    }

    #[test]
    fn failed_roster_send_does_not_register_or_emit_presence() {
        failed_registration_send(true);
    }

    #[test]
    fn flushing_yields_with_more_output_pending() {
        let (stream, _peer) = UnixStream::pair().unwrap();
        let mut connection = Connection {
            stream,
            reader: FrameReader::new(Direction::ClientToServer),
            outgoing: (0..17)
                .map(|_| OutFrame {
                    bytes: vec![1],
                    offset: 0,
                })
                .collect(),
            pending_events: VecDeque::new(),
            client_id: None,
            pending_registration: None,
            deferred_remove: false,
            closing: false,
        };
        let mut writer = FailingWriter::never_fail();
        assert!(flush_outgoing(&mut connection.outgoing, &mut writer, 16).unwrap());
        assert_eq!(connection.outgoing.len(), 1);
        assert!(flush_outgoing(&mut connection.outgoing, &mut writer, 16).unwrap());
        assert!(connection.outgoing.is_empty());
    }

    struct FailingWriter {
        fail_on_call: usize,
        calls: usize,
    }

    impl FailingWriter {
        fn never_fail() -> Self {
            Self {
                fail_on_call: usize::MAX,
                calls: 0,
            }
        }
    }

    impl std::io::Write for FailingWriter {
        fn write(&mut self, bytes: &[u8]) -> io::Result<usize> {
            if self.calls == self.fail_on_call {
                self.calls += 1;
                return Err(io::Error::from(ErrorKind::BrokenPipe));
            }
            self.calls += 1;
            Ok(bytes.len())
        }

        fn flush(&mut self) -> io::Result<()> {
            Ok(())
        }
    }
}
