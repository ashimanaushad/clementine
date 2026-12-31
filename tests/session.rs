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
    let (first, welcome) = session.join(10).unwrap();
    let (second, _) = session.join(20).unwrap();
    assert_eq!((first, second), (1, 2));
    assert_eq!(welcome.frame.request_id, 10);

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
