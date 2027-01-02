//! Live session driver for the terminal editor. The wire revision is independent
//! of Document's revision, which starts at zero after installing a snapshot.
use std::path::Path;
use std::time::{Duration, Instant};

use crate::engine::{Document, Edit};
use crate::protocol::{ClientMessage, Frame, Operation, ServerMessage};
use crate::remote_cursors::RemoteCursors;
use crate::session::{SessionClient, SessionIoError, SessionServer};

pub struct LiveSession {
    server: Option<SessionServer>,
    client: SessionClient,
    pub id: u64,
    pub revision: u64,
    next_request: u64,
    pending_edit: Option<u64>,
    resync: Option<u64>,
    last_cursor: Option<(usize, u64)>,
    pub connected: bool,
}

impl LiveSession {
    pub fn host(path: impl AsRef<Path>) -> Result<(Self, Document), String> {
        let server = SessionServer::bind(path.as_ref(), Document::new())
            .map_err(|e| format!("Cannot start session at {}: {e:?}. Check for an existing socket before removing it", path.as_ref().display()))?;
        Self::connect(path.as_ref(), Some(server))
    }

    pub fn join(path: impl AsRef<Path>) -> Result<(Self, Document), String> {
        Self::connect(path.as_ref(), None)
    }

    fn connect(path: &Path, server: Option<SessionServer>) -> Result<(Self, Document), String> {
        let client = SessionClient::connect(path)
            .map_err(|e| format!("Cannot connect to {}: {e:?}", path.display()))?;
        client.set_nonblocking().map_err(debug_error)?;
        let mut live = Self {
            server,
            client,
            id: 0,
            revision: 0,
            next_request: 2,
            pending_edit: None,
            resync: None,
            last_cursor: None,
            connected: true,
        };
        live.client
            .queue(Frame {
                request_id: 1,
                message: ClientMessage::Hello,
            })
            .map_err(debug_error)?;
        let deadline = Instant::now() + Duration::from_secs(3);
        loop {
            live.drive_io().map_err(debug_error)?;
            match live.client.read_next() {
                Ok(Some(Frame {
                    request_id: 1,
                    message:
                        ServerMessage::Welcome {
                            client_id,
                            revision,
                            document,
                        },
                })) => {
                    let doc = Document::from_bytes(document.as_bytes())
                        .map_err(|e| format!("Invalid welcome: {e:?}"))?;
                    live.id = client_id;
                    live.revision = revision;
                    return Ok((live, doc));
                }
                Ok(Some(frame)) => {
                    return Err(format!("Session refused join: {:?}", frame.message))
                }
                Ok(None) => return Err("Session closed during join".into()),
                Err(e) if would_block(&e) => {}
                Err(e) => return Err(debug_error(e)),
            }
            if Instant::now() >= deadline {
                return Err("Timed out joining session".into());
            }
            std::thread::sleep(Duration::from_millis(2));
        }
    }

    fn request_id(&mut self) -> u64 {
        let id = self.next_request;
        self.next_request = self
            .next_request
            .checked_add(1)
            .expect("request IDs exhausted");
        id
    }

    fn queue(&mut self, message: ClientMessage) -> Result<u64, SessionIoError> {
        let id = self.request_id();
        self.client.queue(Frame {
            request_id: id,
            message,
        })?;
        Ok(id)
    }

    fn drive_io(&mut self) -> Result<(), SessionIoError> {
        if let Some(server) = self.server.as_mut() {
            server.step()?;
        }
        self.client.flush()
    }

    pub fn awaiting_edit(&self) -> bool {
        self.pending_edit.is_some() && self.resync.is_none()
    }

    pub fn can_edit(&self) -> bool {
        self.connected && self.resync.is_none() && self.pending_edit.is_none()
    }

    pub fn blocked_status(&self) -> &'static str {
        if !self.connected {
            "Disconnected - edit not sent"
        } else if self.resync.is_some() {
            "Resyncing - edit not sent"
        } else {
            "Edit pending - try again"
        }
    }

    pub fn edit(&mut self, operation: Operation) -> Result<(), SessionIoError> {
        let id = self.queue(ClientMessage::Edit {
            base_revision: self.revision,
            operation,
        })?;
        self.pending_edit = Some(id);
        Ok(())
    }

    fn resync(&mut self) -> Result<(), SessionIoError> {
        if self.resync.is_none() {
            let id = self.queue(ClientMessage::ResyncRequest)?;
            self.resync = Some(id);
        }
        Ok(())
    }

    fn publish_cursor(&mut self, cursor: usize) -> Result<(), SessionIoError> {
        if self.resync.is_none() && self.last_cursor != Some((cursor, self.revision)) {
            self.queue(ClientMessage::Cursor {
                revision: self.revision,
                position: cursor as u64,
            })?;
            self.last_cursor = Some((cursor, self.revision));
        }
        Ok(())
    }

    pub fn poll(
        &mut self,
        doc: &mut Document,
        cursors: &mut RemoteCursors,
        cursor: &mut usize,
        status: &mut String,
    ) {
        if !self.connected {
            return;
        }
        let result = self.poll_inner(doc, cursors, cursor, status);
        if let Err(error) = result {
            self.connected = false;
            self.pending_edit = None;
            self.resync = None;
            cursors.on_snapshot(&doc.serialize(), cursor);
            *status = format!("Session disconnected - :q to exit ({error:?})");
            if let Some(server) = self.server.as_mut() {
                let _ = server.shutdown();
            }
        }
    }

    fn poll_inner(
        &mut self,
        doc: &mut Document,
        cursors: &mut RemoteCursors,
        cursor: &mut usize,
        status: &mut String,
    ) -> Result<(), SessionIoError> {
        self.drive_io()?;
        // Bound work per tick so keyboard input remains responsive.
        for _ in 0..128 {
            let frame = match self.client.read_next() {
                Ok(Some(frame)) => frame,
                Ok(None) => {
                    return Err(std::io::Error::from(std::io::ErrorKind::UnexpectedEof).into())
                }
                Err(e) if would_block(&e) => break,
                Err(e) => return Err(e),
            };
            match frame.message {
                ServerMessage::Update {
                    origin_client_id,
                    base_revision,
                    new_revision,
                    operation,
                } => {
                    if self.resync.is_some() {
                        continue;
                    }
                    if new_revision <= self.revision
                        && base_revision.checked_add(1) == Some(new_revision)
                    {
                        continue;
                    }
                    if base_revision != self.revision
                        || base_revision.checked_add(1) != Some(new_revision)
                    {
                        self.resync()?;
                        *status = "Revision gap - resyncing".into();
                        continue;
                    }
                    let applied =
                        apply_update(doc, cursors, cursor, self.id, origin_client_id, &operation);
                    if applied.is_err() {
                        self.resync()?;
                        *status = "Invalid update - resyncing".into();
                        continue;
                    }
                    self.revision = new_revision;
                    if origin_client_id == self.id {
                        self.pending_edit = None;
                    }
                    *status = "Document updated".into();
                }
                ServerMessage::EditOk { changed, .. }
                    if self.pending_edit == Some(frame.request_id) =>
                {
                    if !changed {
                        self.pending_edit = None;
                        *status = "No change".into();
                    }
                    // Changed edits are applied only when UPDATE arrives.
                }
                ServerMessage::EditRejected {
                    code,
                    current_revision,
                } => {
                    if self.pending_edit == Some(frame.request_id) {
                        self.pending_edit = None;
                    }
                    *status = format!("Rejected: {code:?} (rev {current_revision}) - resyncing");
                    self.resync()?;
                }
                ServerMessage::Snapshot { revision, document }
                    if self.resync == Some(frame.request_id) =>
                {
                    let Ok(new_doc) = Document::from_bytes(document.as_bytes()) else {
                        return Err(SessionIoError::UnexpectedMessage);
                    };
                    if revision < self.revision {
                        return Err(SessionIoError::UnexpectedMessage);
                    }
                    cursors.on_snapshot(&document, cursor);
                    *doc = new_doc;
                    self.revision = revision;
                    self.resync = None;
                    self.pending_edit = None;
                    self.last_cursor = None;
                    if !status.starts_with("Rejected:") {
                        *status = format!("Resynced to rev {revision}");
                    }
                }
                ServerMessage::Cursor {
                    client_id,
                    revision,
                    position,
                } => {
                    if self.resync.is_none() {
                        cursors.on_cursor_at_revision(
                            self.id,
                            &doc.serialize(),
                            self.revision,
                            client_id,
                            revision,
                            position,
                        );
                    }
                }
                ServerMessage::ClientLeft { client_id } => {
                    cursors.on_client_left(client_id);
                    *status = format!("Client {client_id} left");
                }
                ServerMessage::Error { code, .. } => return Err(SessionIoError::Protocol(code)),
                _ => {}
            }
        }
        self.publish_cursor(*cursor)?;
        self.client.flush()
    }
}

fn apply_update(
    doc: &mut Document,
    cursors: &mut RemoteCursors,
    cursor: &mut usize,
    self_id: u64,
    origin: u64,
    operation: &Operation,
) -> Result<(), ()> {
    let edit = Edit {
        kind: operation.kind,
        start: usize::try_from(operation.start).map_err(|_| ())?,
        end: usize::try_from(operation.end).map_err(|_| ())?,
        payload: operation.text.as_bytes(),
        client_id: origin,
        request_id: 0,
        base_revision: doc.revision(),
    };
    let mut mapped = cursors.clone();
    let mut local = *cursor;
    mapped
        .on_update(self_id, doc.len(), origin, &edit, &mut local)
        .map_err(|_| ())?;
    let accepted = doc.apply(&edit).map_err(|_| ())?;
    if !accepted.changed {
        return Err(());
    }
    *cursors = mapped;
    *cursor = local;
    Ok(())
}

fn would_block(error: &SessionIoError) -> bool {
    matches!(error, SessionIoError::Io(e) if e.kind() == std::io::ErrorKind::WouldBlock)
}

fn debug_error(error: SessionIoError) -> String {
    format!("{error:?}")
}

impl Drop for LiveSession {
    fn drop(&mut self) {
        if self.connected {
            let id = self.request_id();
            let _ = self.client.queue(Frame {
                request_id: id,
                message: ClientMessage::Leave,
            });
            let _ = self.client.flush();
        }
        if let Some(server) = self.server.as_mut() {
            let _ = server.shutdown();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::engine::Kind;
    use std::sync::atomic::{AtomicBool, Ordering};
    use std::sync::Arc;

    fn insert(start: u64, text: &str) -> Operation {
        Operation {
            kind: Kind::Insert,
            start,
            end: start,
            text: text.into(),
        }
    }

    fn wait_until(mut check: impl FnMut() -> bool) {
        let deadline = Instant::now() + Duration::from_secs(5);
        while !check() {
            assert!(Instant::now() < deadline, "session did not converge");
            std::thread::sleep(Duration::from_millis(2));
        }
    }

    #[test]
    fn live_clients_converge_reject_and_disconnect() {
        let path = std::env::temp_dir().join(format!("clem-p85-test-{}.sock", std::process::id()));
        let (mut host, mut host_doc) = LiveSession::host(&path).unwrap();
        let stop = Arc::new(AtomicBool::new(false));
        let worker_stop = Arc::clone(&stop);
        let worker = std::thread::spawn(move || {
            let mut cursors = RemoteCursors::default();
            let mut cursor = 0;
            let mut status = String::new();
            while !worker_stop.load(Ordering::Relaxed) {
                host.poll(&mut host_doc, &mut cursors, &mut cursor, &mut status);
                std::thread::sleep(Duration::from_millis(2));
            }
            (host_doc.serialize(), host.revision)
        });
        let (mut peer, mut doc) = LiveSession::join(&path).unwrap();
        let mut cursors = RemoteCursors::default();
        let mut cursor = 0;
        let mut status = String::new();
        assert_eq!(peer.id, 2);
        peer.edit(insert(0, "a")).unwrap();
        wait_until(|| {
            peer.poll(&mut doc, &mut cursors, &mut cursor, &mut status);
            peer.revision == 1
        });
        assert_eq!(doc.serialize(), "a");
        assert_eq!(cursor, 1);
        // Deliberately submit an old base to exercise the live rejection path.
        let request = peer
            .queue(ClientMessage::Edit {
                base_revision: 0,
                operation: insert(0, "x"),
            })
            .unwrap();
        peer.pending_edit = Some(request);
        wait_until(|| {
            peer.poll(&mut doc, &mut cursors, &mut cursor, &mut status);
            status.starts_with("Rejected: StaleRevision") && peer.can_edit()
        });
        assert_eq!((doc.serialize(), peer.revision), ("a".into(), 1));
        stop.store(true, Ordering::Relaxed);
        assert_eq!(worker.join().unwrap(), ("a".into(), 1));
        wait_until(|| {
            peer.poll(&mut doc, &mut cursors, &mut cursor, &mut status);
            !peer.connected
        });
        assert!(!path.exists());
    }
}
