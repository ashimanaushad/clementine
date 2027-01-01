#![cfg(unix)]

use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::time::Duration;

use clementine::engine::{Document, Kind};
use clementine::protocol::{
    decode_server, encode_client, ClientMessage, ErrorCode, Frame, Operation, ServerMessage,
    HEADER_BYTES, PROTOCOL_VERSION,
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
    assert!(matches!(
        receive(&mut stream).message,
        ServerMessage::Welcome { .. }
    ));
    stream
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

    for (bytes, expected) in [
        (oversized, ErrorCode::FrameTooLarge),
        (version, ErrorCode::VersionMismatch),
        (unknown, ErrorCode::UnknownType),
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
