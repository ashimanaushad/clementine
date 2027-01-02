#![cfg(unix)]

use std::collections::BTreeMap;
use std::io::ErrorKind;
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::mpsc::{self, RecvTimeoutError, Sender};
use std::thread::{self, JoinHandle};
use std::time::Duration;

use clementine::engine::{Document, Edit, Kind};
use clementine::protocol::{ClientMessage, ErrorCode, Frame, Operation, ServerMessage};
use clementine::session::{SessionClient, SessionIoError, SessionServer};

const TIMEOUT: Duration = Duration::from_secs(3);
const INITIAL: &str = "hello\r\nworld\n";
static NEXT_DIR: AtomicUsize = AtomicUsize::new(0);

struct TestDir(PathBuf);

impl TestDir {
    fn new() -> Self {
        loop {
            let path = std::env::temp_dir().join(format!(
                "clementine-collab-{}-{}",
                std::process::id(),
                NEXT_DIR.fetch_add(1, Ordering::Relaxed)
            ));
            match std::fs::create_dir(&path) {
                Ok(()) => return Self(path),
                Err(error) if error.kind() == ErrorKind::AlreadyExists => continue,
                Err(error) => panic!("create test directory: {error}"),
            }
        }
    }

    fn socket(&self) -> PathBuf {
        self.0.join("session.sock")
    }
}

impl Drop for TestDir {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir(&self.0);
    }
}

type Observation = (String, u64);

enum Command {
    Observe(Sender<Observation>),
    Stop,
}

struct Server {
    dir: TestDir,
    commands: Sender<Command>,
    worker: Option<JoinHandle<()>>,
}

impl Server {
    fn start() -> Self {
        Self::start_with(INITIAL)
    }

    fn start_with(initial: &str) -> Self {
        let dir = TestDir::new();
        let mut server = SessionServer::bind(
            dir.socket(),
            Document::from_bytes(initial.as_bytes()).unwrap(),
        )
        .unwrap();
        let (commands, receiver) = mpsc::channel();
        let worker = thread::spawn(move || {
            loop {
                let progress = server.step().unwrap();
                let command = if progress {
                    match receiver.try_recv() {
                        Ok(command) => Some(command),
                        Err(mpsc::TryRecvError::Empty) => None,
                        Err(mpsc::TryRecvError::Disconnected) => break,
                    }
                } else {
                    match receiver.recv_timeout(Duration::from_millis(2)) {
                        Ok(command) => Some(command),
                        Err(RecvTimeoutError::Timeout) => None,
                        Err(RecvTimeoutError::Disconnected) => break,
                    }
                };
                match command {
                    Some(Command::Observe(reply)) => {
                        let doc = server.document();
                        let _ = reply.send((doc.serialize(), doc.revision()));
                    }
                    Some(Command::Stop) => break,
                    None => {}
                }
            }
            server.shutdown().unwrap();
        });
        Self {
            dir,
            commands,
            worker: Some(worker),
        }
    }

    fn observe(&self) -> Observation {
        let (tx, rx) = mpsc::channel();
        self.commands.send(Command::Observe(tx)).unwrap();
        rx.recv_timeout(TIMEOUT).unwrap()
    }

    fn stop(&mut self) {
        if let Some(worker) = self.worker.take() {
            let _ = self.commands.send(Command::Stop);
            let result = worker.join();
            if !thread::panicking() {
                result.unwrap();
            }
        }
    }
}

impl Drop for Server {
    fn drop(&mut self) {
        self.stop();
    }
}

#[derive(Debug, PartialEq, Eq)]
enum UpdateResult {
    Applied,
    Duplicate,
    Resync,
}

// A snapshot's wire revision can differ from Document's internal revision,
// which always starts at zero when constructed from bytes.
struct Replica {
    id: u64,
    document: Document,
    revision: u64,
    pending_edits: BTreeMap<u64, u64>,
    pending_resync: Option<u64>,
    needs_resync: bool,
}

impl Replica {
    fn new(id: u64, revision: u64, text: &str) -> Self {
        Self {
            id,
            document: Document::from_bytes(text.as_bytes()).unwrap(),
            revision,
            pending_edits: BTreeMap::new(),
            pending_resync: None,
            needs_resync: false,
        }
    }

    fn state(&self) -> Observation {
        (self.document.serialize(), self.revision)
    }

    fn begin_edit(&mut self, request: u64, base: u64) {
        assert_ne!(request, 0);
        assert!(!self.needs_resync);
        assert!(self.pending_edits.insert(request, base).is_none());
    }

    fn on_edit_ok(&mut self, request: u64, revision: u64, changed: bool) {
        let base = self.pending_edits.remove(&request).expect("unknown edit");
        assert_eq!(
            revision,
            if changed {
                base.checked_add(1).unwrap()
            } else {
                base
            }
        );
        // Only UPDATE changes the document.
    }

    fn on_edit_rejected(&mut self, request: u64, code: ErrorCode) {
        self.pending_edits.remove(&request).expect("unknown edit");
        if code == ErrorCode::StaleRevision {
            self.needs_resync = true;
        }
    }

    fn apply_update(&mut self, origin: u64, base: u64, next: u64, op: &Operation) -> UpdateResult {
        if next <= self.revision {
            return UpdateResult::Duplicate;
        }
        if self.needs_resync || base != self.revision || base.checked_add(1) != Some(next) {
            self.needs_resync = true;
            return UpdateResult::Resync;
        }
        let (Ok(start), Ok(end)) = (usize::try_from(op.start), usize::try_from(op.end)) else {
            self.needs_resync = true;
            return UpdateResult::Resync;
        };
        let result = self.document.apply(&Edit {
            kind: op.kind,
            start,
            end,
            payload: op.text.as_bytes(),
            client_id: origin,
            request_id: 0,
            base_revision: self.document.revision(),
        });
        match result {
            Ok(accepted) if accepted.changed => {
                self.revision = next;
                UpdateResult::Applied
            }
            _ => {
                self.needs_resync = true;
                UpdateResult::Resync
            }
        }
    }

    fn receive_update(&mut self, frame: &Frame<ServerMessage>) -> UpdateResult {
        assert_eq!(frame.request_id, 0);
        let ServerMessage::Update {
            origin_client_id,
            base_revision,
            new_revision,
            operation,
        } = &frame.message
        else {
            panic!("expected update");
        };
        self.apply_update(*origin_client_id, *base_revision, *new_revision, operation)
    }

    fn begin_resync(&mut self, request: u64) {
        assert_ne!(request, 0);
        assert!(self.pending_resync.is_none());
        self.needs_resync = true;
        self.pending_resync = Some(request);
    }

    fn install_snapshot(&mut self, request: u64, revision: u64, text: &str) -> bool {
        if self.pending_resync != Some(request) || revision < self.revision {
            return false;
        }
        let Ok(document) = Document::from_bytes(text.as_bytes()) else {
            return false;
        };
        self.document = document;
        self.revision = revision;
        self.pending_resync = None;
        self.needs_resync = false;
        true
    }
}

struct Client {
    wire: SessionClient,
    replica: Replica,
}

impl Client {
    fn join(server: &Server, id: u64, revision: u64, text: &str) -> Self {
        let mut wire = SessionClient::connect(server.dir.socket()).unwrap();
        wire.set_read_timeout(Some(TIMEOUT)).unwrap();
        wire.send(Frame {
            request_id: 1,
            message: ClientMessage::Hello,
        })
        .unwrap();
        let frame = receive(&mut wire);
        assert_eq!(frame.request_id, 1);
        match frame.message {
            ServerMessage::Welcome {
                client_id,
                revision: r,
                document,
            } => {
                assert_eq!((client_id, r, document.as_str()), (id, revision, text));
                Self {
                    wire,
                    replica: Replica::new(client_id, r, &document),
                }
            }
            other => panic!("expected welcome, got {other:?}"),
        }
    }

    fn expect_update(&mut self, origin: u64, base: u64, op: &Operation) {
        let frame = receive(&mut self.wire);
        assert_eq!(frame.request_id, 0);
        match frame.message {
            ServerMessage::Update {
                origin_client_id,
                base_revision,
                new_revision,
                operation,
            } => {
                assert_eq!(origin_client_id, origin);
                assert_eq!(base_revision, base);
                assert_eq!(new_revision, base.checked_add(1).unwrap());
                assert_eq!(&operation, op);
                assert_eq!(
                    self.replica
                        .apply_update(origin, base, new_revision, &operation),
                    UpdateResult::Applied
                );
            }
            other => panic!("expected update, got {other:?}"),
        }
    }

    fn resync(&mut self, request: u64, revision: u64, text: &str) {
        self.replica.begin_resync(request);
        self.wire.send_resync(request).unwrap();
        let frame = receive(&mut self.wire);
        assert_eq!(frame.request_id, request);
        match frame.message {
            ServerMessage::Snapshot {
                revision: r,
                document,
            } => {
                assert_eq!((r, document.as_str()), (revision, text));
                assert!(self.replica.install_snapshot(request, r, &document));
            }
            other => panic!("expected snapshot, got {other:?}"),
        }
    }

    // A response on this connection is an ordering barrier. Inspect it without
    // replacing the replica, so it cannot hide an unexpected update.
    fn barrier(&mut self, request: u64, revision: u64, text: &str) {
        self.wire.send_resync(request).unwrap();
        let frame = receive(&mut self.wire);
        assert_eq!(frame.request_id, request);
        assert_eq!(
            frame.message,
            ServerMessage::Snapshot {
                revision,
                document: text.into()
            }
        );
    }
}

fn receive(wire: &mut SessionClient) -> Frame<ServerMessage> {
    wire.read_next().unwrap().expect("connection closed")
}

fn op(kind: Kind, start: u64, end: u64, text: &str) -> Operation {
    Operation {
        kind,
        start,
        end,
        text: text.into(),
    }
}

fn assert_state(server: &Server, clients: &[&Client], text: &str, revision: u64) {
    let expected = (text.to_owned(), revision);
    assert_eq!(server.observe(), expected);
    for client in clients {
        assert_eq!(client.replica.state(), expected);
        assert!(client.replica.pending_edits.is_empty());
        assert!(!client.replica.needs_resync);
    }
}

fn edit(
    origin: &mut Client,
    peer: Option<&mut Client>,
    request: u64,
    operation: Operation,
    changed: bool,
) {
    let base = origin.replica.revision;
    let before = origin.replica.state();
    origin.replica.begin_edit(request, base);
    origin
        .wire
        .send_edit(request, base, operation.clone())
        .unwrap();
    let frame = receive(&mut origin.wire);
    assert_eq!(frame.request_id, request);
    let ServerMessage::EditOk {
        revision,
        changed: actual,
    } = frame.message
    else {
        panic!("expected edit acknowledgement");
    };
    assert_eq!(actual, changed);
    origin.replica.on_edit_ok(request, revision, actual);
    assert_eq!(origin.replica.state(), before);
    if changed {
        origin.expect_update(origin.replica.id, base, &operation);
        if let Some(peer) = peer {
            peer.expect_update(origin.replica.id, base, &operation);
        }
    } else {
        assert_eq!(origin.replica.state(), before);
    }
}

fn reject(
    client: &mut Client,
    request: u64,
    base: u64,
    operation: Operation,
    code: ErrorCode,
    revision: u64,
) {
    let before = client.replica.state();
    client.replica.begin_edit(request, base);
    client.wire.send_edit(request, base, operation).unwrap();
    let frame = receive(&mut client.wire);
    assert_eq!(frame.request_id, request);
    assert_eq!(
        frame.message,
        ServerMessage::EditRejected {
            code,
            current_revision: revision
        }
    );
    client.replica.on_edit_rejected(request, code);
    assert_eq!(client.replica.state(), before);
}

#[test]
fn two_clients_converge_through_edits_and_reconnect() {
    use Kind::{Delete as D, Insert as I, Replace as R};

    let mut server = Server::start();
    let mut a = Client::join(&server, 1, 0, INITIAL);
    assert_state(&server, &[&a], INITIAL, 0);
    let mut b = Client::join(&server, 2, 0, INITIAL);
    assert_ne!(a.replica.id, b.replica.id);
    assert_state(&server, &[&a, &b], INITIAL, 0);

    edit(&mut a, Some(&mut b), 101, op(I, 0, 0, "é"), true);
    assert_state(&server, &[&a, &b], "éhello\r\nworld\n", 1);
    edit(&mut b, Some(&mut a), 102, op(I, 8, 8, "中"), true);
    assert_state(&server, &[&a, &b], "éhello\r中\nworld\n", 2);
    edit(
        &mut a,
        Some(&mut b),
        103,
        op(I, 18, 18, "🙂e\u{301}\n"),
        true,
    );
    assert_state(&server, &[&a, &b], "éhello\r中\nworld\n🙂e\u{301}\n", 3);
    edit(&mut b, Some(&mut a), 104, op(D, 2, 3, ""), true);
    assert_state(&server, &[&a, &b], "éello\r中\nworld\n🙂e\u{301}\n", 4);
    edit(&mut a, Some(&mut b), 105, op(D, 7, 10, ""), true);
    assert_state(&server, &[&a, &b], "éello\r\nworld\n🙂e\u{301}\n", 5);
    edit(&mut b, Some(&mut a), 106, op(D, 5, 9, ""), true);
    assert_state(&server, &[&a, &b], "éellorld\n🙂e\u{301}\n", 6);
    edit(&mut a, Some(&mut b), 107, op(R, 0, 2, "x"), true);
    assert_state(&server, &[&a, &b], "xellorld\n🙂e\u{301}\n", 7);
    edit(&mut b, Some(&mut a), 108, op(R, 0, 1, "猫犬"), true);
    assert_state(&server, &[&a, &b], "猫犬ellorld\n🙂e\u{301}\n", 8);
    edit(&mut a, Some(&mut b), 109, op(R, 0, 3, "雪"), true);
    assert_state(&server, &[&a, &b], "雪犬ellorld\n🙂e\u{301}\n", 9);
    edit(&mut b, Some(&mut a), 110, op(R, 9, 13, "界\né"), true);
    let r10 = "雪犬ell界\né\n🙂e\u{301}\n";
    assert_state(&server, &[&a, &b], r10, 10);

    edit(&mut a, Some(&mut b), 111, op(I, 0, 0, ""), false);
    a.barrier(901, 10, r10);
    b.barrier(901, 10, r10);
    assert_state(&server, &[&a, &b], r10, 10);
    edit(&mut b, Some(&mut a), 112, op(D, 3, 3, ""), false);
    b.barrier(902, 10, r10);
    a.barrier(902, 10, r10);
    assert_state(&server, &[&a, &b], r10, 10);

    // A cursor is a byte offset at a named revision. A stale report must
    // disappear before the next valid report, and the peer stays connected.
    let b_local_cursor = 0;
    let mut remote_cursors = BTreeMap::new();
    a.wire.send_cursor(201, 10, 3).unwrap();
    let cursor = receive(&mut b.wire);
    assert_eq!(cursor.request_id, 0);
    assert_eq!(
        cursor.message,
        ServerMessage::Cursor {
            client_id: 1,
            revision: 10,
            position: 3
        }
    );
    remote_cursors.insert(1, (10, 3));
    a.wire.send_cursor(202, 9, 3).unwrap();
    a.wire.send_cursor(203, 10, 6).unwrap();
    let cursor = receive(&mut b.wire);
    assert_eq!(cursor.request_id, 0);
    assert_eq!(
        cursor.message,
        ServerMessage::Cursor {
            client_id: 1,
            revision: 10,
            position: 6
        }
    );
    remote_cursors.insert(1, (10, 6));
    assert_eq!(remote_cursors.get(&1), Some(&(10, 6)));
    assert_eq!(b_local_cursor, 0);
    assert_state(&server, &[&a, &b], r10, 10);

    edit(&mut a, Some(&mut b), 113, op(I, 0, 0, "!"), true);
    let r11 = "!雪犬ell界\né\n🙂e\u{301}\n";
    assert_state(&server, &[&a, &b], r11, 11);
    reject(
        &mut b,
        114,
        10,
        op(I, 0, 0, "old"),
        ErrorCode::StaleRevision,
        11,
    );
    assert!(b.replica.needs_resync);
    assert_eq!(server.observe(), (r11.into(), 11));
    assert_eq!(a.replica.state(), b.replica.state());
    b.resync(115, 11, r11);
    assert_state(&server, &[&a, &b], r11, 11);

    // Byte 2 lies inside the three-byte character 雪.
    reject(&mut b, 116, 11, op(D, 2, 3, ""), ErrorCode::Utf8, 11);
    a.barrier(903, 11, r11);
    b.barrier(903, 11, r11);
    assert_state(&server, &[&a, &b], r11, 11);
    reject(&mut a, 117, 11, op(D, 5, 4, ""), ErrorCode::Range, 11);
    a.barrier(904, 11, r11);
    b.barrier(904, 11, r11);
    assert_state(&server, &[&a, &b], r11, 11);

    // Back-to-back edits after restoring a nonzero snapshot revision.
    edit(&mut b, Some(&mut a), 118, op(I, 0, 0, "?"), true);
    let r12 = "?!雪犬ell界\né\n🙂e\u{301}\n";
    assert_state(&server, &[&a, &b], r12, 12);
    b.wire.send_leave(204).unwrap();
    let left = receive(&mut a.wire);
    assert_eq!(left.request_id, 0);
    assert_eq!(left.message, ServerMessage::ClientLeft { client_id: 2 });
    drop(b);
    assert_state(&server, &[&a], r12, 12);
    edit(&mut a, None, 119, op(I, 0, 0, "+"), true);
    let r13 = "+?!雪犬ell界\né\n🙂e\u{301}\n";
    assert_state(&server, &[&a], r13, 13);

    let mut c = Client::join(&server, 3, 13, r13);
    assert_ne!(c.replica.id, a.replica.id);
    assert_eq!(c.replica.document.len(), 27);
    assert_state(&server, &[&a, &c], r13, 13);
    edit(&mut c, Some(&mut a), 120, op(I, 27, 27, "終"), true);
    assert_state(&server, &[&a, &c], "+?!雪犬ell界\né\n🙂e\u{301}\n終", 14);

    let socket = server.dir.socket();
    server.stop();
    assert!(!socket.exists());
    assert!(a.wire.read_next().unwrap().is_none());
    assert!(c.wire.read_next().unwrap().is_none());
    assert!(matches!(
        SessionClient::connect(socket),
        Err(SessionIoError::Io(error))
            if matches!(error.kind(), ErrorKind::NotFound | ErrorKind::ConnectionRefused)
    ));
}

#[test]
fn replica_detects_gaps_duplicates_and_recovers_atomically() {
    let mut replica = Replica::new(2, 4, "é\r\n");
    let insert = op(Kind::Insert, 0, 0, "中");
    let update = |base_revision, new_revision| Frame {
        request_id: 0,
        message: ServerMessage::Update {
            origin_client_id: 1,
            base_revision,
            new_revision,
            operation: insert.clone(),
        },
    };
    let before = replica.state();

    assert_eq!(replica.receive_update(&update(5, 6)), UpdateResult::Resync);
    assert!(replica.needs_resync);
    assert_eq!(replica.state(), before);
    assert_eq!(
        replica.receive_update(&update(3, 4)),
        UpdateResult::Duplicate
    );
    assert_eq!(replica.state(), before);
    replica.begin_resync(42);
    assert!(!replica.install_snapshot(41, 6, "wrong request"));
    assert!(!replica.install_snapshot(42, 6, "invalid\0text"));
    assert!(!replica.install_snapshot(42, 3, "older snapshot"));
    assert_eq!(replica.state(), before);
    assert_eq!(replica.pending_resync, Some(42));
    assert!(replica.install_snapshot(42, 6, "é\r\n"));
    assert!(!replica.needs_resync);
    assert_eq!(replica.receive_update(&update(6, 7)), UpdateResult::Applied);
    assert_eq!(replica.state(), ("中é\r\n".into(), 7));
    assert_eq!(
        replica.receive_update(&update(6, 7)),
        UpdateResult::Duplicate
    );
    assert_eq!(replica.state(), ("中é\r\n".into(), 7));

    assert_eq!(replica.receive_update(&update(7, 9)), UpdateResult::Resync);
    assert_eq!(replica.state(), ("中é\r\n".into(), 7));
    let mut max = Replica::new(1, u64::MAX - 1, "");
    assert_eq!(
        max.apply_update(2, u64::MAX, 0, &insert),
        UpdateResult::Duplicate
    );
    assert_eq!(u64::MAX.checked_add(1), None);
    let mut invalid = Replica::new(1, 0, "é");
    assert_eq!(
        invalid.apply_update(2, 0, 1, &op(Kind::Delete, 1, 2, "")),
        UpdateResult::Resync
    );
    assert_eq!(invalid.state(), ("é".into(), 0));
}

#[test]
fn two_clients_move_independently() {
    use clementine::remote_cursors::RemoteCursors;

    struct Peer {
        client: Client,
        local: usize,
        remote: RemoteCursors,
    }
    impl Peer {
        fn move_to(&mut self, pos: usize, request: u64) {
            assert!(self
                .client
                .replica
                .document
                .serialize()
                .is_char_boundary(pos));
            self.local = pos;
            self.client
                .wire
                .send_cursor(request, self.client.replica.revision, pos as u64)
                .unwrap();
        }
        fn receive_cursor(&mut self, id: u64, revision: u64, pos: usize) {
            let frame = receive(&mut self.client.wire);
            assert_eq!(frame.request_id, 0);
            assert_eq!(
                frame.message,
                ServerMessage::Cursor {
                    client_id: id,
                    revision,
                    position: pos as u64,
                }
            );
            let replica = &self.client.replica;
            self.remote.on_cursor_at_revision(
                replica.id,
                &replica.document.serialize(),
                replica.revision,
                id,
                revision,
                pos as u64,
            );
        }
        fn remote_position(&self, id: u64) -> Option<usize> {
            self.remote
                .iter()
                .find(|(&peer, _)| peer == id)
                .map(|(_, state)| state.position)
        }
        fn map(&mut self, origin: u64, operation: &Operation) {
            let replica = &self.client.replica;
            let edit = Edit {
                kind: operation.kind,
                start: operation.start as usize,
                end: operation.end as usize,
                payload: operation.text.as_bytes(),
                client_id: origin,
                request_id: 0,
                base_revision: replica.document.revision(),
            };
            self.remote
                .on_update(
                    replica.id,
                    replica.document.len(),
                    origin,
                    &edit,
                    &mut self.local,
                )
                .unwrap();
        }
    }

    let initial = "aé\nmiddle\n猫z\n";
    let mut server = Server::start_with(initial);
    let mut a = Peer {
        client: Client::join(&server, 1, 0, initial),
        local: 0,
        remote: RemoteCursors::default(),
    };
    let mut b = Peer {
        client: Client::join(&server, 2, 0, initial),
        local: 0,
        remote: RemoteCursors::default(),
    };

    a.move_to(1, 201);
    b.move_to(14, 202);
    b.receive_cursor(1, 0, 1);
    a.receive_cursor(2, 0, 14);
    assert_eq!((a.local, b.local), (1, 14));
    for (request, pos) in [(203, 3), (204, 0), (205, 1)] {
        a.move_to(pos, request);
        b.receive_cursor(1, 0, pos);
        assert_eq!(b.local, 14);
        assert_eq!(b.remote_position(1), Some(pos));
    }
    assert_eq!(a.remote_position(2), Some(14));

    let insert = op(Kind::Insert, 0, 0, "界");
    a.map(1, &insert);
    b.map(1, &insert);
    edit(&mut a.client, Some(&mut b.client), 301, insert, true);
    assert_state(&server, &[&a.client, &b.client], "界aé\nmiddle\n猫z\n", 1);
    assert_eq!(
        (a.local, b.local, a.remote_position(2), b.remote_position(1)),
        (4, 17, Some(17), Some(4))
    );

    let delete = op(Kind::Delete, 0, 3, "");
    a.map(1, &delete);
    b.map(1, &delete);
    edit(&mut a.client, Some(&mut b.client), 302, delete, true);
    assert_state(&server, &[&a.client, &b.client], initial, 2);
    assert_eq!(
        (a.local, b.local, a.remote_position(2), b.remote_position(1)),
        (1, 14, Some(14), Some(1))
    );

    let covering = op(Kind::Delete, 0, 3, "");
    a.map(2, &covering);
    b.map(2, &covering);
    edit(&mut b.client, Some(&mut a.client), 303, covering, true);
    let final_text = "\nmiddle\n猫z\n";
    assert_state(&server, &[&a.client, &b.client], final_text, 3);
    assert_eq!(
        (a.local, b.local, a.remote_position(2), b.remote_position(1)),
        (0, 11, Some(11), Some(0))
    );
    assert!(final_text.is_char_boundary(a.local));

    b.client.wire.send_cursor(401, 2, 0).unwrap();
    b.client.wire.send_cursor(402, 3, 9).unwrap(); // inside 猫
    b.client.wire.send_cursor(403, 3, 999).unwrap();
    // A snapshot reply orders all prior messages on A's connection.
    b.client.barrier(404, 3, final_text);
    a.client.barrier(405, 3, final_text);
    assert_eq!(a.remote_position(2), Some(11));
    assert_eq!((a.local, b.local), (0, 11));

    b.client.wire.send_leave(406).unwrap();
    let left = receive(&mut a.client.wire);
    assert_eq!(left.message, ServerMessage::ClientLeft { client_id: 2 });
    a.remote.on_client_left(2);
    assert_eq!(a.remote_position(2), None);
    server.stop();
}
