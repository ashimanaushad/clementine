#![cfg(unix)]

use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::PathBuf;
use std::process::{Child, Command, Stdio};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::thread;
use std::time::{Duration, Instant};

use clementine::engine::{Document, Kind};
use clementine::protocol::{
    decode_server, encode_client, ClientMessage, ErrorCode, Frame, Operation, ServerMessage,
    HEADER_BYTES, PROTOCOL_MAX_SNAPSHOT_DOC_BYTES, PROTOCOL_MAX_WELCOME_DOC_BYTES,
    PROTOCOL_VERSION,
};
use clementine::session::{SessionClient, SessionIoError, SessionServer};

static NEXT_DIR: AtomicUsize = AtomicUsize::new(0);

struct TestDir(PathBuf);

impl TestDir {
    fn new() -> Self {
        loop {
            let path = std::env::temp_dir().join(format!(
                "clementine-edge-{}-{}",
                std::process::id(),
                NEXT_DIR.fetch_add(1, Ordering::Relaxed)
            ));
            match fs::create_dir(&path) {
                Ok(()) => return Self(path),
                Err(error) if error.kind() == io::ErrorKind::AlreadyExists => continue,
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
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn connect(dir: &TestDir) -> UnixStream {
    let stream = UnixStream::connect(dir.socket()).unwrap();
    stream
        .set_read_timeout(Some(Duration::from_secs(2)))
        .unwrap();
    stream
}

fn receive(stream: &mut UnixStream) -> Frame<ServerMessage> {
    let mut header = [0; HEADER_BYTES];
    stream.read_exact(&mut header).unwrap();
    let length = u32::from_be_bytes(header[16..20].try_into().unwrap()) as usize;
    let mut bytes = header.to_vec();
    bytes.resize(HEADER_BYTES + length, 0);
    stream.read_exact(&mut bytes[HEADER_BYTES..]).unwrap();
    decode_server(&bytes).unwrap()
}

fn no_response(stream: &mut UnixStream) {
    stream.set_nonblocking(true).unwrap();
    let error = stream.read(&mut [0]).unwrap_err();
    assert_eq!(error.kind(), io::ErrorKind::WouldBlock);
    stream.set_nonblocking(false).unwrap();
}

fn hello() -> Vec<u8> {
    encode_client(&Frame {
        request_id: 1,
        message: ClientMessage::Hello,
    })
    .unwrap()
}

fn edit(revision: u64) -> Vec<u8> {
    encode_client(&Frame {
        request_id: 2,
        message: ClientMessage::Edit {
            base_revision: revision,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "é\n".into(),
            },
        },
    })
    .unwrap()
}

fn join(server: &mut SessionServer, dir: &TestDir) -> UnixStream {
    let mut stream = connect(dir);
    stream.write_all(&hello()).unwrap();
    server.step().unwrap();
    let client_id = match receive(&mut stream).message {
        ServerMessage::Welcome { client_id, .. } => client_id,
        message => panic!("expected WELCOME, got {message:?}"),
    };
    assert!(matches!(
        receive(&mut stream).message,
        ServerMessage::ClientRoster { client_ids } if client_ids.contains(&client_id)
    ));
    server.step().unwrap();
    stream
}

#[test]
fn late_joiner_receives_current_document_revision_and_later_updates() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut first = join(&mut server, &dir);

    send_frame(
        &mut first,
        10,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "é\r\n".into(),
            },
        },
    );
    server.step().unwrap();
    assert_eq!(receive(&mut first).request_id, 10);
    assert_eq!(receive(&mut first).request_id, 0);

    send_frame(
        &mut first,
        11,
        ClientMessage::Edit {
            base_revision: 1,
            operation: Operation {
                kind: Kind::Insert,
                start: 4,
                end: 4,
                text: "!".into(),
            },
        },
    );
    server.step().unwrap();
    assert_eq!(receive(&mut first).request_id, 11);
    assert_eq!(receive(&mut first).request_id, 0);

    let mut late = connect(&dir);
    send_frame(&mut late, 20, ClientMessage::Hello);
    server.step().unwrap();
    let welcome = receive(&mut late);
    assert_eq!(welcome.request_id, 20);
    assert_eq!(
        welcome.message,
        ServerMessage::Welcome {
            client_id: 2,
            revision: 2,
            document: "é\r\n!".into(),
        }
    );
    assert_eq!(
        receive(&mut late).message,
        ServerMessage::ClientRoster {
            client_ids: vec![1, 2]
        }
    );
    server.step().unwrap();
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    send_frame(
        &mut late,
        21,
        ClientMessage::Edit {
            base_revision: 2,
            operation: Operation {
                kind: Kind::Insert,
                start: 5,
                end: 5,
                text: "?".into(),
            },
        },
    );
    server.step().unwrap();
    assert!(matches!(
        receive(&mut late),
        Frame {
            request_id: 21,
            message: ServerMessage::EditOk {
                revision: 3,
                changed: true
            }
        }
    ));
    let update = receive(&mut late);
    assert_eq!(update.request_id, 0);
    assert!(matches!(
        update.message,
        ServerMessage::Update {
            origin_client_id: 2,
            base_revision: 2,
            new_revision: 3,
            ..
        }
    ));
    server.step().unwrap();
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 3,
            ..
        }
    ));
    assert_eq!(server.document().serialize(), "é\r\n!?");
    assert_eq!(server.document().revision(), 3);
}

#[test]
fn clients_receive_accepted_updates_in_strict_revision_order() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut first = join(&mut server, &dir);
    let mut second = join(&mut server, &dir);
    let mut third = join(&mut server, &dir);
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 3 }
    );
    assert_eq!(
        receive(&mut second).message,
        ServerMessage::ClientJoined { client_id: 3 }
    );

    for (client_id, base_revision, request_id, text) in
        [(1, 0, 10, "a"), (2, 1, 20, "b"), (3, 2, 30, "c")]
    {
        let client = match client_id {
            1 => &mut first,
            2 => &mut second,
            3 => &mut third,
            _ => unreachable!(),
        };
        send_frame(
            client,
            request_id,
            ClientMessage::Edit {
                base_revision,
                operation: Operation {
                    kind: Kind::Insert,
                    start: base_revision,
                    end: base_revision,
                    text: text.into(),
                },
            },
        );
        server.step().unwrap();
        let response = receive(client);
        assert_eq!(response.request_id, request_id);
        assert!(matches!(
            response.message,
            ServerMessage::EditOk { revision, changed: true }
                if revision == base_revision + 1
        ));
        let own_update = receive(client);
        assert_eq!(own_update.request_id, 0);
        assert!(matches!(
            own_update.message,
            ServerMessage::Update {
                origin_client_id,
                base_revision: update_base,
                new_revision,
                ..
            } if origin_client_id == client_id
                && update_base == base_revision
                && new_revision == base_revision + 1
        ));

        server.step().unwrap();
        for (peer_id, peer) in [(&1, &mut first), (&2, &mut second), (&3, &mut third)] {
            if *peer_id == client_id {
                continue;
            }
            let update = receive(peer);
            assert_eq!(update.request_id, 0);
            assert!(matches!(
                update.message,
                ServerMessage::Update {
                    origin_client_id,
                    base_revision: update_base,
                    new_revision,
                    ..
                } if origin_client_id == client_id
                    && update_base == base_revision
                    && new_revision == base_revision + 1
            ));
        }
    }
    assert_eq!(server.document().serialize(), "abc");
    assert_eq!(server.document().revision(), 3);
}

#[test]
fn blocked_late_joiner_gets_initial_state_then_updates_in_revision_order() {
    let dir = TestDir::new();
    let document = Document::from_bytes(&vec![b'x'; 700_000]).unwrap();
    let mut server = SessionServer::bind(dir.socket(), document).unwrap();

    let mut first = connect(&dir);
    send_frame(&mut first, 1, ClientMessage::Hello);
    let (mut first, _) = read_frames_while_stepping(&mut server, first, 2);
    let mut second = connect(&dir);
    send_frame(&mut second, 1, ClientMessage::Hello);
    let (mut second, _) = read_frames_while_stepping(&mut server, second, 2);
    server.step().unwrap();
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    send_frame(
        &mut first,
        2,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "!".into(),
            },
        },
    );
    server.step().unwrap();
    assert_eq!(receive(&mut first).request_id, 2);
    assert_eq!(receive(&mut first).request_id, 0);
    assert_eq!(receive(&mut second).request_id, 0);

    // Keep the late joiner unread; its WELCOME is larger than the socket send
    // buffer, so registration stays pending while existing clients continue.
    let mut late = connect(&dir);
    send_frame(&mut late, 3, ClientMessage::Hello);
    server.step().unwrap();

    send_frame(
        &mut first,
        4,
        ClientMessage::Edit {
            base_revision: 1,
            operation: Operation {
                kind: Kind::Insert,
                start: 1,
                end: 1,
                text: "a".into(),
            },
        },
    );
    server.step().unwrap();
    assert!(matches!(
        receive(&mut first),
        Frame {
            request_id: 4,
            message: ServerMessage::EditOk {
                revision: 2,
                changed: true
            }
        }
    ));
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Update {
            origin_client_id: 1,
            new_revision: 2,
            ..
        }
    ));
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update {
            origin_client_id: 1,
            new_revision: 2,
            ..
        }
    ));

    send_frame(
        &mut second,
        5,
        ClientMessage::Edit {
            base_revision: 2,
            operation: Operation {
                kind: Kind::Insert,
                start: 2,
                end: 2,
                text: "b".into(),
            },
        },
    );
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second),
        Frame {
            request_id: 5,
            message: ServerMessage::EditOk {
                revision: 3,
                changed: true
            }
        }
    ));
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 3,
            ..
        }
    ));
    server.step().unwrap();
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 3,
            ..
        }
    ));

    let (_late, frames) = read_frames_while_stepping(&mut server, late, 4);
    match &frames[0].message {
        ServerMessage::Welcome {
            client_id,
            revision,
            document,
        } => {
            assert_eq!((*client_id, *revision), (3, 1));
            assert_eq!(document.len(), 700_001);
            assert!(document.starts_with('!'));
        }
        message => panic!("expected WELCOME, got {message:?}"),
    }
    assert_eq!(
        frames[1].message,
        ServerMessage::ClientRoster {
            client_ids: vec![1, 2, 3]
        }
    );
    assert_eq!(
        frames[2].message,
        ServerMessage::Update {
            origin_client_id: 1,
            base_revision: 1,
            new_revision: 2,
            operation: Operation {
                kind: Kind::Insert,
                start: 1,
                end: 1,
                text: "a".into(),
            },
        }
    );
    assert_eq!(frames[2].request_id, 0);
    assert_eq!(
        frames[3].message,
        ServerMessage::Update {
            origin_client_id: 2,
            base_revision: 2,
            new_revision: 3,
            operation: Operation {
                kind: Kind::Insert,
                start: 2,
                end: 2,
                text: "b".into(),
            },
        }
    );
    assert_eq!(frames[3].request_id, 0);
    assert_eq!(server.document().revision(), 3);
    assert_eq!(server.document().len(), 700_003);
}

#[test]
fn join_rejects_document_over_welcome_limit_and_closes() {
    let dir = TestDir::new();
    let document = Document::from_bytes(&vec![b'w'; PROTOCOL_MAX_WELCOME_DOC_BYTES + 1]).unwrap();
    let mut server = SessionServer::bind(dir.socket(), document).unwrap();
    let mut stream = connect(&dir);
    send_frame(&mut stream, 55, ClientMessage::Hello);
    server.step().unwrap();

    let response = receive(&mut stream);
    assert_eq!(response.request_id, 0);
    assert_eq!(
        response.message,
        ServerMessage::Error {
            code: ErrorCode::LimitExceeded,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(stream.read(&mut [0]).unwrap(), 0);
    assert_eq!(server.document().revision(), 0);
    assert_eq!(server.document().len(), PROTOCOL_MAX_WELCOME_DOC_BYTES + 1);
}

#[test]
fn oversized_resync_snapshot_returns_fatal_zero_id_error() {
    let dir = TestDir::new();
    let document = Document::from_bytes(&vec![b's'; PROTOCOL_MAX_WELCOME_DOC_BYTES]).unwrap();
    let mut server = SessionServer::bind(dir.socket(), document).unwrap();

    let mut first = connect(&dir);
    send_frame(&mut first, 1, ClientMessage::Hello);
    let (mut first, _) = read_frames_while_stepping(&mut server, first, 2);
    let mut second = connect(&dir);
    send_frame(&mut second, 1, ClientMessage::Hello);
    let (mut second, _) = read_frames_while_stepping(&mut server, second, 2);
    server.step().unwrap();
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    send_frame(
        &mut first,
        2,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: u64::try_from(PROTOCOL_MAX_WELCOME_DOC_BYTES).unwrap(),
                end: u64::try_from(PROTOCOL_MAX_WELCOME_DOC_BYTES).unwrap(),
                text: "123456789".into(),
            },
        },
    );
    server.step().unwrap();
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::EditOk {
            revision: 1,
            changed: true
        }
    ));
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Update {
            new_revision: 1,
            ..
        }
    ));
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update {
            new_revision: 1,
            ..
        }
    ));
    assert_eq!(server.document().len(), PROTOCOL_MAX_SNAPSHOT_DOC_BYTES + 1);

    // A second frame coalesced after the failing resync must not be dispatched.
    let mut requests = encode_client(&Frame {
        request_id: 77,
        message: ClientMessage::ResyncRequest,
    })
    .unwrap();
    requests.extend_from_slice(
        &encode_client(&Frame {
            request_id: 78,
            message: ClientMessage::Edit {
                base_revision: 1,
                operation: Operation {
                    kind: Kind::Insert,
                    start: 0,
                    end: 0,
                    text: "ignored".into(),
                },
            },
        })
        .unwrap(),
    );
    first.write_all(&requests).unwrap();
    server.step().unwrap();

    let response = receive(&mut first);
    assert_eq!(response.request_id, 0);
    assert_eq!(
        response.message,
        ServerMessage::Error {
            code: ErrorCode::LimitExceeded,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(server.document().revision(), 1);
    assert_eq!(server.document().len(), PROTOCOL_MAX_SNAPSHOT_DOC_BYTES + 1);
    match first.read(&mut [0]) {
        Ok(0) => {}
        Err(error) if error.kind() == io::ErrorKind::ConnectionReset => {}
        result => panic!("expected closed connection, got {result:?}"),
    }
    assert_eq!(
        receive(&mut second).message,
        ServerMessage::ClientLeft { client_id: 1 }
    );
}

fn read_frames_while_stepping(
    server: &mut SessionServer,
    stream: UnixStream,
    count: usize,
) -> (UnixStream, Vec<Frame<ServerMessage>>) {
    let reader = thread::spawn(move || {
        let mut stream = stream;
        let frames = (0..count).map(|_| receive(&mut stream)).collect();
        (stream, frames)
    });
    let deadline = Instant::now() + Duration::from_secs(5);
    while !reader.is_finished() && Instant::now() < deadline {
        server.step().unwrap();
        thread::sleep(Duration::from_millis(1));
    }
    assert!(reader.is_finished(), "server did not finish sending frames");
    reader.join().unwrap()
}

fn send_frame(stream: &mut UnixStream, request_id: u64, message: ClientMessage) {
    stream
        .write_all(
            &encode_client(&Frame {
                request_id,
                message,
            })
            .unwrap(),
        )
        .unwrap();
}

#[test]
fn blocked_registration_does_not_block_clients_and_keeps_presence_order() {
    let dir = TestDir::new();
    let document = Document::from_bytes(&vec![b'x'; 700_000]).unwrap();
    let mut server = SessionServer::bind(dir.socket(), document).unwrap();

    let first = connect(&dir);
    let mut first = first;
    send_frame(&mut first, 1, ClientMessage::Hello);
    let (mut first, first_frames) = read_frames_while_stepping(&mut server, first, 2);
    assert!(matches!(
        first_frames[0].message,
        ServerMessage::Welcome { client_id: 1, .. }
    ));
    assert_eq!(
        first_frames[1].message,
        ServerMessage::ClientRoster {
            client_ids: vec![1]
        }
    );

    let second = connect(&dir);
    let mut second = second;
    send_frame(&mut second, 1, ClientMessage::Hello);
    let (mut second, second_frames) = read_frames_while_stepping(&mut server, second, 2);
    assert!(matches!(
        second_frames[0].message,
        ServerMessage::Welcome { client_id: 2, .. }
    ));
    assert_eq!(
        second_frames[1].message,
        ServerMessage::ClientRoster {
            client_ids: vec![1, 2]
        }
    );
    server.step().unwrap();
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    // A large initial document makes WELCOME exceed the Unix socket send
    // buffer. Keep this joiner unread while established clients exchange data.
    let mut third = connect(&dir);
    send_frame(&mut third, 1, ClientMessage::Hello);
    let mut fourth = connect(&dir);
    send_frame(&mut fourth, 1, ClientMessage::Hello);
    server.step().unwrap();
    no_response(&mut fourth);

    send_frame(
        &mut first,
        2,
        ClientMessage::Cursor {
            revision: 0,
            position: 12,
        },
    );
    server.step().unwrap();
    assert_eq!(
        receive(&mut second).message,
        ServerMessage::Cursor {
            client_id: 1,
            revision: 0,
            position: 12,
        }
    );

    // The leave is held until the staged roster has been sent. The second
    // established client can still submit an edit while the joiner is blocked.
    send_frame(&mut first, 3, ClientMessage::Leave);
    server.step().unwrap();
    send_frame(
        &mut second,
        2,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "z".into(),
            },
        },
    );
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::EditOk {
            revision: 1,
            changed: true
        }
    ));
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 1,
            ..
        }
    ));

    let (mut third, third_frames) = read_frames_while_stepping(&mut server, third, 5);
    assert!(
        matches!(
            third_frames[0].message,
            ServerMessage::Welcome {
                client_id: 3,
                revision: 0,
                ..
            }
        ),
        "unexpected third welcome: {:?}",
        third_frames[0]
    );
    assert_eq!(
        third_frames[1].message,
        ServerMessage::ClientRoster {
            client_ids: vec![1, 2, 3]
        }
    );
    assert_eq!(
        third_frames[2].message,
        ServerMessage::Cursor {
            client_id: 1,
            revision: 0,
            position: 12
        }
    );
    assert!(matches!(
        third_frames[3].message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 1,
            ..
        }
    ));
    assert_eq!(
        third_frames[4].message,
        ServerMessage::ClientLeft { client_id: 1 }
    );
    assert_eq!(
        receive(&mut second).message,
        ServerMessage::ClientJoined { client_id: 3 }
    );
    assert_eq!(
        receive(&mut second).message,
        ServerMessage::ClientLeft { client_id: 1 }
    );

    // The queued fourth HELLO is staged only after the first registration
    // completes and deferred departures are applied. Then disconnect client 2
    // while the fourth client is also not reading its large WELCOME.
    drop(second);
    server.step().unwrap();
    send_frame(
        &mut third,
        2,
        ClientMessage::Cursor {
            revision: 1,
            position: 0,
        },
    );
    server.step().unwrap();

    let (fourth, fourth_frames) = read_frames_while_stepping(&mut server, fourth, 4);
    assert!(matches!(
        fourth_frames[0].message,
        ServerMessage::Welcome { client_id: 4, .. }
    ));
    assert_eq!(
        fourth_frames[1].message,
        ServerMessage::ClientRoster {
            client_ids: vec![2, 3, 4]
        }
    );
    assert_eq!(
        fourth_frames[2].message,
        ServerMessage::Cursor {
            client_id: 3,
            revision: 1,
            position: 0
        }
    );
    assert_eq!(
        fourth_frames[3].message,
        ServerMessage::ClientLeft { client_id: 2 }
    );
    assert_eq!(
        receive(&mut third).message,
        ServerMessage::ClientJoined { client_id: 4 }
    );
    assert_eq!(
        receive(&mut third).message,
        ServerMessage::ClientLeft { client_id: 2 }
    );
    drop(fourth);
}

#[test]
fn fragmented_headers_and_payloads_are_dispatched_only_when_complete() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let length = edit(0).len();
    for split in 1..length {
        let mut stream = join(&mut server, &dir);
        let revision = server.document().revision();
        let bytes = edit(revision);
        stream.write_all(&bytes[..split]).unwrap();
        server.step().unwrap();
        assert_eq!(server.document().revision(), revision);
        no_response(&mut stream);
        stream.write_all(&bytes[split..]).unwrap();
        server.step().unwrap();
        assert!(matches!(
            receive(&mut stream).message,
            ServerMessage::EditOk { revision: r, changed: true } if r == revision + 1
        ));
        assert!(matches!(
            receive(&mut stream).message,
            ServerMessage::Update { .. }
        ));
        drop(stream);
        server.step().unwrap();
    }
    assert_eq!(server.document().revision(), (length - 1) as u64);
}

#[test]
fn invalid_envelopes_return_specific_errors_and_close() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut oversized = hello();
    oversized[16..20].copy_from_slice(&u32::MAX.to_be_bytes());
    let mut version = hello();
    version[4..6].copy_from_slice(&(PROTOCOL_VERSION + 1).to_be_bytes());
    let mut unknown = hello();
    unknown[6..8].copy_from_slice(&u16::MAX.to_be_bytes());
    let mut wrong_direction = hello();
    wrong_direction[6..8].copy_from_slice(&2u16.to_be_bytes());

    for (bytes, expected) in [
        (oversized, ErrorCode::FrameTooLarge),
        (version, ErrorCode::VersionMismatch),
        (unknown, ErrorCode::UnknownType),
        (wrong_direction, ErrorCode::InvalidDirection),
    ] {
        let mut stream = connect(&dir);
        stream.write_all(&bytes).unwrap();
        server.step().unwrap();
        let response = receive(&mut stream);
        assert_eq!(response.request_id, 0);
        assert_eq!(
            response.message,
            ServerMessage::Error {
                code: expected,
                supported_version: PROTOCOL_VERSION,
            }
        );
        assert_eq!(stream.read(&mut [0]).unwrap(), 0);
        drop(join(&mut server, &dir));
        server.step().unwrap();
    }
}

#[test]
fn edit_before_hello_is_fatal_invalid_state() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut stream = connect(&dir);
    stream.write_all(&edit(0)).unwrap();
    server.step().unwrap();

    let response = receive(&mut stream);
    assert_eq!(response.request_id, 0);
    assert_eq!(
        response.message,
        ServerMessage::Error {
            code: ErrorCode::InvalidState,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(stream.read(&mut [0]).unwrap(), 0);
}

#[test]
fn second_hello_after_registration_is_fatal_invalid_state() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut stream = join(&mut server, &dir);
    send_frame(&mut stream, 2, ClientMessage::Hello);
    server.step().unwrap();

    let response = receive(&mut stream);
    assert_eq!(response.request_id, 0);
    assert_eq!(
        response.message,
        ServerMessage::Error {
            code: ErrorCode::InvalidState,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(stream.read(&mut [0]).unwrap(), 0);
}

#[test]
fn server_echoes_request_ids_for_edit_and_snapshot_responses() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut first = join(&mut server, &dir);
    let mut second = join(&mut server, &dir);
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    let edit_request_id = 41;
    send_frame(
        &mut second,
        edit_request_id,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "a".into(),
            },
        },
    );
    server.step().unwrap();
    let edit_ok = receive(&mut second);
    assert_eq!(edit_ok.request_id, edit_request_id);
    assert!(matches!(
        edit_ok.message,
        ServerMessage::EditOk {
            revision: 1,
            changed: true
        }
    ));
    assert_eq!(receive(&mut second).request_id, 0);
    server.step().unwrap();
    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Update { .. }
    ));

    let rejected_request_id = 42;
    send_frame(
        &mut second,
        rejected_request_id,
        ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "stale".into(),
            },
        },
    );
    server.step().unwrap();
    let rejected = receive(&mut second);
    assert_eq!(rejected.request_id, rejected_request_id);
    assert!(matches!(
        rejected.message,
        ServerMessage::EditRejected {
            code: ErrorCode::StaleRevision,
            current_revision: 1
        }
    ));
    // A rejected edit must not broadcast an update to other clients.
    no_response(&mut first);

    let snapshot_request_id = 43;
    send_frame(
        &mut second,
        snapshot_request_id,
        ClientMessage::ResyncRequest,
    );
    server.step().unwrap();
    let snapshot = receive(&mut second);
    assert_eq!(snapshot.request_id, snapshot_request_id);
    assert_eq!(
        snapshot.message,
        ServerMessage::Snapshot {
            revision: 1,
            document: "a".into(),
        }
    );
}

#[test]
fn zero_request_id_is_fatal_malformed_frame() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut invalid_hello = hello();
    invalid_hello[8..16].fill(0);
    let mut stream = connect(&dir);
    stream.write_all(&invalid_hello).unwrap();
    server.step().unwrap();

    let response = receive(&mut stream);
    assert_eq!(response.request_id, 0);
    assert_eq!(
        response.message,
        ServerMessage::Error {
            code: ErrorCode::MalformedFrame,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(stream.read(&mut [0]).unwrap(), 0);
}

#[test]
fn version_one_clients_are_rejected_by_the_v2_server() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut legacy_hello = hello();
    legacy_hello[4..6].copy_from_slice(&1u16.to_be_bytes());
    let mut stream = connect(&dir);
    stream.write_all(&legacy_hello).unwrap();
    server.step().unwrap();

    assert_eq!(
        receive(&mut stream).message,
        ServerMessage::Error {
            code: ErrorCode::VersionMismatch,
            supported_version: PROTOCOL_VERSION,
        }
    );
    assert_eq!(stream.read(&mut [0]).unwrap(), 0);
}

#[test]
fn client_cannot_send_server_presence_messages() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    for message in [
        ServerMessage::ClientRoster {
            client_ids: vec![1],
        },
        ServerMessage::ClientJoined { client_id: 1 },
    ] {
        let bytes = clementine::protocol::encode_server(&Frame {
            request_id: 0,
            message,
        })
        .unwrap();
        let mut stream = connect(&dir);
        stream.write_all(&bytes).unwrap();
        server.step().unwrap();
        assert_eq!(
            receive(&mut stream).message,
            ServerMessage::Error {
                code: ErrorCode::InvalidDirection,
                supported_version: PROTOCOL_VERSION,
            }
        );
        match stream.read(&mut [0]) {
            Ok(0) => {}
            Err(error) if error.kind() == io::ErrorKind::ConnectionReset => {}
            result => panic!("expected closed connection, got {result:?}"),
        }
    }
}

#[test]
fn disconnect_during_header_or_payload_leaves_document_unchanged() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let bytes = edit(0);
    for end in [1, HEADER_BYTES - 1, HEADER_BYTES, bytes.len() - 1] {
        let mut stream = join(&mut server, &dir);
        stream.write_all(&bytes[..end]).unwrap();
        server.step().unwrap();
        drop(stream);
        server.step().unwrap();
        assert_eq!(server.document().revision(), 0);
        assert_eq!(server.document().serialize(), "");
    }
    let _healthy = join(&mut server, &dir);
}

#[test]
fn refused_connection_is_reported_to_client() {
    let dir = TestDir::new();
    let listener = UnixListener::bind(dir.socket()).unwrap();
    drop(listener);
    let error = SessionClient::connect(dir.socket()).unwrap_err();
    assert!(matches!(
        error,
        SessionIoError::Io(error) if error.kind() == io::ErrorKind::ConnectionRefused
    ));
}

#[test]
fn server_can_start_and_stop_repeatedly_at_the_same_path() {
    let dir = TestDir::new();
    for _ in 0..10 {
        let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
        let mut stream = join(&mut server, &dir);
        drop(server);
        assert!(!dir.socket().exists());
        assert_eq!(stream.read(&mut [0]).unwrap(), 0);
    }
}

#[test]
fn disconnect_does_not_stop_other_clients() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let first = join(&mut server, &dir);
    let mut second = join(&mut server, &dir);
    drop(first);
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::ClientLeft { client_id: 1 }
    ));
    second.write_all(&edit(0)).unwrap();
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::EditOk { .. }
    ));
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update { .. }
    ));
    assert_eq!(server.document().serialize(), "é\n");
}

#[test]
fn two_clients_serialize_requests_and_keep_server_owned_identity() {
    use clementine::protocol::Frame;

    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut first = SessionClient::connect(dir.socket()).unwrap();
    first
        .set_read_timeout(Some(Duration::from_secs(2)))
        .unwrap();
    let mut second = SessionClient::connect(dir.socket()).unwrap();
    second
        .set_read_timeout(Some(Duration::from_secs(2)))
        .unwrap();

    // Drive the nonblocking server between protocol requests.
    first
        .send(Frame {
            request_id: 1,
            message: ClientMessage::Hello,
        })
        .unwrap();
    server.step().unwrap();
    assert_eq!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::Welcome {
            client_id: 1,
            revision: 0,
            document: String::new()
        }
    );
    assert_eq!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::ClientRoster {
            client_ids: vec![1]
        }
    );
    second
        .send(Frame {
            request_id: 1,
            message: ClientMessage::Hello,
        })
        .unwrap();
    server.step().unwrap();
    server.step().unwrap();
    assert_eq!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::Welcome {
            client_id: 2,
            revision: 0,
            document: String::new()
        }
    );
    assert_eq!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::ClientRoster {
            client_ids: vec![1, 2]
        }
    );
    assert!(matches!(
        second.read_next(),
        Err(SessionIoError::Io(error)) if error.kind() == io::ErrorKind::WouldBlock
    ));
    assert_eq!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    let insert = |start, text: &str| Operation {
        kind: Kind::Insert,
        start,
        end: start,
        text: text.to_owned(),
    };
    // Request A then B; the event loop assigns revisions in arrival order.
    first.send_edit(2, 0, insert(0, "A")).unwrap();
    server.step().unwrap();
    assert!(matches!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::EditOk {
            revision: 1,
            changed: true
        }
    ));
    assert!(matches!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 1,
            base_revision: 0,
            new_revision: 1,
            ..
        }
    ));
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 1,
            new_revision: 1,
            ..
        }
    ));

    second.send_edit(2, 1, insert(1, "B")).unwrap();
    server.step().unwrap();
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::EditOk {
            revision: 2,
            changed: true
        }
    ));
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 2,
            base_revision: 1,
            new_revision: 2,
            ..
        }
    ));
    server.step().unwrap();
    assert!(matches!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 2,
            ..
        }
    ));
    assert_eq!(server.document().revision(), 2);
    assert_eq!(server.document().serialize(), "AB");

    // There is no client ID field on EDIT. Even when client 1 sends the
    // numeric value assigned to client 2 in other request fields, UPDATE
    // identity still comes from client 1's accepted connection.
    first.send_edit(3, 2, insert(2, "client_id=2")).unwrap();
    server.step().unwrap();
    assert!(matches!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::EditOk { revision: 3, .. }
    ));
    assert!(matches!(
        first.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 1,
            new_revision: 3,
            ..
        }
    ));
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 1,
            new_revision: 3,
            ..
        }
    ));

    drop(first);
    server.step().unwrap();
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::ClientLeft { client_id: 1 }
    ));
    second.send_edit(3, 3, insert(13, "!")).unwrap();
    server.step().unwrap();
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::EditOk {
            revision: 4,
            changed: true
        }
    ));
    assert!(matches!(
        second.read_next().unwrap().unwrap().message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 4,
            ..
        }
    ));
    assert_eq!(server.document().serialize(), "ABclient_id=2!");
}

#[test]
fn forged_client_id_in_edit_is_rejected_and_cannot_change_broadcast_identity() {
    let dir = TestDir::new();
    let mut server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let mut first = join(&mut server, &dir);
    let mut second = join(&mut server, &dir);
    assert_eq!(
        receive(&mut first).message,
        ServerMessage::ClientJoined { client_id: 2 }
    );

    // EDIT has no client ID field. Append an attempted identity and adjust the
    // declared payload length to make the forged request internally framed.
    let mut forged = encode_client(&Frame {
        request_id: 3,
        message: ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "forged".into(),
            },
        },
    })
    .unwrap();
    let payload_length = u32::from_be_bytes(forged[16..20].try_into().unwrap());
    forged.extend_from_slice(&2u64.to_be_bytes());
    forged[16..20].copy_from_slice(&(payload_length + 8).to_be_bytes());
    first.write_all(&forged).unwrap();
    server.step().unwrap();

    assert!(matches!(
        receive(&mut first).message,
        ServerMessage::Error {
            code: ErrorCode::MalformedFrame,
            ..
        }
    ));
    assert_eq!(first.read(&mut [0]).unwrap(), 0);
    assert_eq!(server.document().revision(), 0);
    assert_eq!(server.document().serialize(), "");
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::ClientLeft { client_id: 1 }
    ));

    // The other connection remains client 2 and its accepted update is
    // broadcast with the ID assigned to that connection.
    second.write_all(&edit(0)).unwrap();
    server.step().unwrap();
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::EditOk {
            revision: 1,
            changed: true
        }
    ));
    assert!(matches!(
        receive(&mut second).message,
        ServerMessage::Update {
            origin_client_id: 2,
            new_revision: 1,
            ..
        }
    ));
    assert_eq!(server.document().serialize(), "é\n");
}

struct ChildGuard(Child);

impl Drop for ChildGuard {
    fn drop(&mut self) {
        if self.0.try_wait().ok().flatten().is_none() {
            let _ = self.0.kill();
            let _ = self.0.wait();
        }
    }
}

#[test]
fn cli_sigint_and_sigterm_remove_the_session_socket() {
    use std::os::raw::c_int;

    extern "C" {
        fn kill(pid: c_int, signal: c_int) -> c_int;
    }

    for signal_number in [2, 15] {
        let dir = TestDir::new();
        let socket = dir.0.join(format!("signal-{signal_number}.sock"));
        let child = Command::new(env!("CARGO_BIN_EXE_clementine"))
            .arg("--serve")
            .arg(&socket)
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
            .unwrap();
        let mut child = ChildGuard(child);

        let startup_deadline = Instant::now() + Duration::from_secs(3);
        while !socket.exists() {
            assert!(
                child.0.try_wait().unwrap().is_none(),
                "CLI exited before creating a socket for signal {signal_number}"
            );
            assert!(
                Instant::now() < startup_deadline,
                "CLI did not create a socket for signal {signal_number}"
            );
            std::thread::sleep(Duration::from_millis(10));
        }

        let pid = c_int::try_from(child.0.id()).unwrap();
        // SAFETY: `pid` identifies the child process started above, and the
        // signal number is one of the POSIX signals under test.
        assert_eq!(unsafe { kill(pid, signal_number) }, 0);

        let shutdown_deadline = Instant::now() + Duration::from_secs(3);
        let status = loop {
            if let Some(status) = child.0.try_wait().unwrap() {
                break status;
            }
            assert!(
                Instant::now() < shutdown_deadline,
                "CLI did not shut down after signal {signal_number}"
            );
            std::thread::sleep(Duration::from_millis(10));
        };
        assert!(
            status.success(),
            "CLI failed after signal {signal_number}: {status}"
        );
        assert!(
            !socket.exists(),
            "CLI left the socket behind after signal {signal_number}"
        );
    }
}

#[test]
fn socket_is_private_to_session_owner() {
    use std::os::unix::fs::PermissionsExt;

    let dir = TestDir::new();
    let server = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    assert_eq!(
        fs::metadata(dir.socket()).unwrap().permissions().mode() & 0o777,
        0o600
    );
    drop(server);
    assert!(!dir.socket().exists());
}

#[test]
fn stop_closes_idle_partial_and_unread_connections() {
    use std::sync::atomic::AtomicBool;
    use std::sync::{mpsc, Arc};
    use std::thread;

    let dir = TestDir::new();
    // A large welcome cannot fit in the usual Unix socket send buffer.
    let document = Document::from_bytes(&vec![b'x'; 900_000]).unwrap();
    let mut server = SessionServer::bind(dir.socket(), document).unwrap();
    let idle = connect(&dir);
    let mut partial = connect(&dir);
    partial.write_all(&hello()[..3]).unwrap();
    let mut unread = connect(&dir);
    unread.write_all(&hello()).unwrap();
    server.step().unwrap();

    let stop = Arc::new(AtomicBool::new(false));
    let thread_stop = Arc::clone(&stop);
    let (done_tx, done_rx) = mpsc::channel();
    let worker = thread::spawn(move || {
        let result = server.run_until(&thread_stop);
        let stopped = !server.step().unwrap();
        let repeated = server.shutdown();
        done_tx.send((result, stopped, repeated)).unwrap();
    });
    stop.store(true, Ordering::Relaxed);
    let (result, stopped, repeated) = done_rx
        .recv_timeout(Duration::from_secs(3))
        .expect("session shutdown exceeded deadline");
    result.unwrap();
    assert!(stopped);
    repeated.unwrap();
    worker.join().unwrap();
    assert!(!dir.socket().exists());
    // Closing the server must not require the peers to read their replies.
    drop((idle, partial, unread));

    let mut restarted = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    let _client = join(&mut restarted, &dir);
    restarted.shutdown().unwrap();
    assert!(!dir.socket().exists());
}

#[test]
fn shutdown_is_idempotent_and_does_not_remove_a_later_session() {
    let dir = TestDir::new();
    let mut first = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    first.shutdown().unwrap();
    let mut second = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    first.shutdown().unwrap();
    drop(first);
    assert!(dir.socket().exists());
    let _client = join(&mut second, &dir);
}

#[test]
fn shutdown_does_not_remove_replacement_socket_bound_while_original_is_active() {
    let dir = TestDir::new();
    let mut original = SessionServer::bind(dir.socket(), Document::new()).unwrap();

    // Simulate the original path being replaced while its listener is still
    // alive. The replacement server must retain ownership of the new path.
    fs::remove_file(dir.socket()).unwrap();
    let mut replacement = SessionServer::bind(dir.socket(), Document::new()).unwrap();
    original.shutdown().unwrap();

    assert!(dir.socket().exists());
    let _client = join(&mut replacement, &dir);
    assert_eq!(replacement.document().revision(), 0);
    replacement.shutdown().unwrap();
    assert!(!dir.socket().exists());
}
