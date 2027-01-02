use clementine::engine::Kind;
use clementine::protocol::{ClientMessage, ErrorCode, Frame, Operation, ServerMessage};
use clementine::session::{Audience, Session};

fn edit(request_id: u64, revision: u64, text: &str) -> Frame<ClientMessage> {
    Frame {
        request_id,
        message: ClientMessage::Edit {
            base_revision: revision,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: text.into(),
            },
        },
    }
}

#[test]
fn joined_clients_receive_updates_and_recover_from_stale_edits() {
    let mut session = Session::default();
    let (first, first_deliveries) = session.join(10).unwrap();
    let (second, second_deliveries) = session.join(20).unwrap();
    assert_eq!((first, second), (1, 2));
    assert_eq!(first_deliveries[0].frame.request_id, 10);
    assert!(matches!(
        &first_deliveries[1].frame.message,
        ServerMessage::ClientRoster { client_ids } if client_ids == &[first]
    ));
    assert_eq!(first_deliveries[2].audience, Audience::PeersOf(first));
    assert!(matches!(
        &second_deliveries[1].frame.message,
        ServerMessage::ClientRoster { client_ids } if client_ids == &[first, second]
    ));
    assert!(matches!(
        &second_deliveries[2].frame.message,
        ServerMessage::ClientJoined { client_id } if *client_id == second
    ));

    let deliveries = session.dispatch(second, edit(21, 0, "é\r\n")).unwrap();
    assert_eq!(deliveries.len(), 2);
    assert_eq!(deliveries[0].audience, Audience::Client(second));
    assert_eq!(deliveries[1].audience, Audience::Joined);
    assert!(matches!(&deliveries[1].frame.message,
        ServerMessage::Update { origin_client_id: 2, operation, .. } if operation.text == "é\r\n"));

    let rejected = session.dispatch(first, edit(11, 0, "old")).unwrap();
    assert!(matches!(
        rejected[0].frame.message,
        ServerMessage::EditRejected {
            code: ErrorCode::StaleRevision,
            current_revision: 1
        }
    ));
    let snapshot = session
        .dispatch(
            first,
            Frame {
                request_id: 12,
                message: ClientMessage::ResyncRequest,
            },
        )
        .unwrap();
    assert!(matches!(&snapshot[0].frame.message,
        ServerMessage::Snapshot { revision: 1, document } if document == "é\r\n"));
    session.dispatch(first, edit(13, 1, "new")).unwrap();
    assert_eq!(session.document().serialize(), "newé\r\n");

    let left = session.leave(first).unwrap();
    assert!(matches!(
        left.frame.message,
        ServerMessage::ClientLeft { client_id: 1 }
    ));
    assert!(session.leave(first).is_none());
}

#[test]
fn no_op_and_cursor_delivery() {
    let mut session = Session::default();
    let (first, _) = session.join(1).unwrap();
    let (second, _) = session.join(2).unwrap();
    let result = session.dispatch(first, edit(3, 0, "")).unwrap();
    assert_eq!(result.len(), 1);
    assert!(matches!(
        result[0].frame.message,
        ServerMessage::EditOk {
            revision: 0,
            changed: false
        }
    ));
    let cursor = |revision| Frame {
        request_id: 4,
        message: ClientMessage::Cursor {
            revision,
            position: 0,
        },
    };
    let result = session.dispatch(second, cursor(0)).unwrap();
    assert_eq!(result[0].audience, Audience::PeersOf(second));
    assert!(matches!(
        result[0].frame.message,
        ServerMessage::Cursor { client_id: 2, .. }
    ));
    assert!(session.dispatch(second, cursor(1)).unwrap().is_empty());
}

#[cfg(unix)]
mod sockets {
    use std::io::Write;
    use std::os::unix::net::UnixStream;
    use std::path::PathBuf;
    use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
    use std::sync::Arc;
    use std::thread::{self, JoinHandle};
    use std::time::Duration;

    use clementine::engine::{Document, Kind};
    use clementine::protocol::{ErrorCode, Operation, ServerMessage};
    use clementine::session::{SessionClient, SessionServer};

    static NEXT: AtomicUsize = AtomicUsize::new(0);

    struct Server {
        dir: PathBuf,
        path: PathBuf,
        stop: Arc<AtomicBool>,
        thread: Option<JoinHandle<()>>,
    }

    impl Server {
        fn start() -> Self {
            let dir = std::env::temp_dir().join(format!(
                "clementine-session-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
            std::fs::create_dir(&dir).unwrap();
            let path = dir.join("session.sock");
            let mut server = SessionServer::bind(&path, Document::new()).unwrap();
            let stop = Arc::new(AtomicBool::new(false));
            let thread_stop = Arc::clone(&stop);
            let thread = thread::spawn(move || server.run_until(&thread_stop).unwrap());
            Self {
                dir,
                path,
                stop,
                thread: Some(thread),
            }
        }

        fn client(&self) -> SessionClient {
            let client = SessionClient::connect(&self.path).unwrap();
            client
                .set_read_timeout(Some(Duration::from_secs(3)))
                .unwrap();
            client
        }
    }

    impl Drop for Server {
        fn drop(&mut self) {
            self.stop.store(true, Ordering::Relaxed);
            if let Some(thread) = self.thread.take() {
                let _ = thread.join();
            }
            let _ = std::fs::remove_dir(&self.dir);
        }
    }

    fn operation(text: &str) -> Operation {
        Operation {
            kind: Kind::Insert,
            start: 0,
            end: 0,
            text: text.into(),
        }
    }

    fn next(client: &mut SessionClient) -> ServerMessage {
        client.read_next().unwrap().unwrap().message
    }

    #[test]
    fn two_clients_sync_while_another_frame_is_partial() {
        let server = Server::start();
        let mut partial = UnixStream::connect(&server.path).unwrap();
        partial.write_all(b"CLM1\x00").unwrap();
        let mut first = server.client();
        let mut second = server.client();
        assert_eq!(first.hello(1).unwrap(), (1, 0, String::new()));
        assert_eq!(first.client_ids(), &[1]);
        assert_eq!(second.hello(1).unwrap(), (2, 0, String::new()));
        assert_eq!(second.client_ids(), &[1, 2]);
        assert!(matches!(
            next(&mut first),
            ServerMessage::ClientJoined { client_id: 2 }
        ));
        assert_eq!(first.client_ids(), &[1, 2]);

        second.send_edit(2, 0, operation("é")).unwrap();
        assert!(matches!(
            next(&mut second),
            ServerMessage::EditOk {
                revision: 1,
                changed: true
            }
        ));
        assert!(matches!(
            next(&mut second),
            ServerMessage::Update {
                origin_client_id: 2,
                ..
            }
        ));
        assert!(matches!(
            next(&mut first),
            ServerMessage::Update {
                origin_client_id: 2,
                ..
            }
        ));

        first.send_edit(2, 0, operation("old")).unwrap();
        assert!(matches!(
            next(&mut first),
            ServerMessage::EditRejected {
                code: ErrorCode::StaleRevision,
                current_revision: 1
            }
        ));
        first.send_resync(3).unwrap();
        assert!(
            matches!(next(&mut first), ServerMessage::Snapshot { revision: 1, document } if document == "é")
        );
        first.send_cursor(4, 1, 2).unwrap();
        assert!(matches!(
            next(&mut second),
            ServerMessage::Cursor {
                client_id: 1,
                position: 2,
                ..
            }
        ));
        first.send_leave(5).unwrap();
        assert!(matches!(
            next(&mut second),
            ServerMessage::ClientLeft { client_id: 1 }
        ));
        assert_eq!(second.client_ids(), &[2]);
        second.send_edit(3, 1, operation("x")).unwrap();
        assert!(matches!(
            next(&mut second),
            ServerMessage::EditOk {
                revision: 2,
                changed: true
            }
        ));
    }
}
