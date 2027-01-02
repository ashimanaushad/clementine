use clementine::engine::{Error as EngineError, Kind};
use clementine::protocol::*;

fn operation(kind: Kind, text: &str) -> Operation {
    Operation {
        kind,
        start: 5,
        end: if kind == Kind::Insert { 5 } else { 9 },
        text: text.to_owned(),
    }
}

#[test]
fn client_messages_round_trip() {
    let mut messages = vec![
        ClientMessage::Hello,
        ClientMessage::Cursor {
            revision: 7,
            position: 12,
        },
        ClientMessage::Leave,
        ClientMessage::ResyncRequest,
    ];
    for (kind, text) in [
        (Kind::Insert, "é中"),
        (Kind::Delete, ""),
        (Kind::Replace, "a\r\ne\u{301}"),
    ] {
        messages.push(ClientMessage::Edit {
            base_revision: 6,
            operation: operation(kind, text),
        });
    }
    for message in messages {
        let frame = Frame {
            request_id: 19,
            message,
        };
        let encoded = encode_client(&frame).unwrap();
        assert_eq!(decode_client(&encoded).unwrap(), frame);
    }
}

#[test]
fn server_messages_round_trip() {
    let messages = [
        (
            19,
            ServerMessage::Welcome {
                client_id: 4,
                revision: 2,
                document: "é\r\n".into(),
            },
        ),
        (
            19,
            ServerMessage::EditOk {
                revision: 2,
                changed: false,
            },
        ),
        (
            19,
            ServerMessage::EditOk {
                revision: 3,
                changed: true,
            },
        ),
        (
            19,
            ServerMessage::EditRejected {
                code: ErrorCode::StaleRevision,
                current_revision: 3,
            },
        ),
        (
            0,
            ServerMessage::Update {
                origin_client_id: 4,
                base_revision: 2,
                new_revision: 3,
                operation: operation(Kind::Replace, "x"),
            },
        ),
        (
            0,
            ServerMessage::Cursor {
                client_id: 4,
                revision: 3,
                position: 5,
            },
        ),
        (
            0,
            ServerMessage::Error {
                code: ErrorCode::VersionMismatch,
                supported_version: PROTOCOL_VERSION,
            },
        ),
        (0, ServerMessage::ClientLeft { client_id: 4 }),
        (
            19,
            ServerMessage::Snapshot {
                revision: 3,
                document: String::new(),
            },
        ),
    ];
    for (request_id, message) in messages {
        let frame = Frame {
            request_id,
            message,
        };
        let encoded = encode_server(&frame).unwrap();
        assert_eq!(decode_server(&encoded).unwrap(), frame);
    }
}

#[test]
fn cursor_layouts_have_distinct_golden_vectors() {
    let client = Frame {
        request_id: 0x0102,
        message: ClientMessage::Cursor {
            revision: 0x0304,
            position: 0x0506,
        },
    };
    let expected = [
        b'C', b'L', b'M', b'1', 0, 1, 0, 7, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0,
        3, 4, 0, 0, 0, 0, 0, 0, 5, 6,
    ];
    assert_eq!(encode_client(&client).unwrap(), expected);
    let server = Frame {
        request_id: 0,
        message: ServerMessage::Cursor {
            client_id: 1,
            revision: 2,
            position: 3,
        },
    };
    let expected = [
        b'C', b'L', b'M', b'1', 0, 1, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24, 0, 0, 0, 0, 0, 0,
        0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 3,
    ];
    assert_eq!(encode_server(&server).unwrap(), expected);
}

#[test]
fn operation_golden_vector() {
    let frame = Frame {
        request_id: 1,
        message: ClientMessage::Edit {
            base_revision: 2,
            operation: Operation {
                kind: Kind::Insert,
                start: 3,
                end: 3,
                text: "é".into(),
            },
        },
    };
    let expected = [
        b'C', b'L', b'M', b'1', 0, 1, 0, 3, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 34, 0, 0, 0, 0, 0, 0,
        0, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 2, 0xc3, 0xa9,
    ];
    assert_eq!(encode_client(&frame).unwrap(), expected);
}

#[test]
fn engine_error_mapping_and_wire_codes() {
    for (error, code) in [
        (EngineError::InvalidOp, 100u16),
        (EngineError::StaleRevision, 101),
        (EngineError::Range, 102),
        (EngineError::Utf8, 103),
        (EngineError::Nul, 104),
        (EngineError::Limit, 105),
        (EngineError::RevisionOverflow, 106),
    ] {
        let wire = ErrorCode::from(error);
        assert_eq!(EngineError::try_from(wire), Ok(error));
        let frame = Frame {
            request_id: 1,
            message: ServerMessage::EditRejected {
                code: wire,
                current_revision: 2,
            },
        };
        let encoded = encode_server(&frame).unwrap();
        assert_eq!(&encoded[20..22], &code.to_be_bytes());
        assert_eq!(decode_server(&encoded).unwrap(), frame);
    }
    for (wire, code) in [
        (ErrorCode::VersionMismatch, 1u16),
        (ErrorCode::FrameTooLarge, 2),
        (ErrorCode::MalformedFrame, 3),
        (ErrorCode::UnknownType, 4),
        (ErrorCode::InvalidDirection, 5),
        (ErrorCode::InvalidState, 6),
        (ErrorCode::LimitExceeded, 7),
        (ErrorCode::InternalError, 8),
    ] {
        let frame = Frame {
            request_id: 0,
            message: ServerMessage::Error {
                code: wire,
                supported_version: 1,
            },
        };
        let encoded = encode_server(&frame).unwrap();
        assert_eq!(&encoded[20..22], &code.to_be_bytes());
        assert_eq!(decode_server(&encoded).unwrap(), frame);
    }
}
#[test]
fn stream_accepts_every_split_and_coalesced_frames() {
    let frames = [
        Frame {
            request_id: 1,
            message: ClientMessage::Hello,
        },
        Frame {
            request_id: 2,
            message: ClientMessage::Leave,
        },
        Frame {
            request_id: 3,
            message: ClientMessage::Edit {
                base_revision: 0,
                operation: operation(Kind::Insert, "é\r\n"),
            },
        },
    ];
    let bytes: Vec<u8> = frames
        .iter()
        .flat_map(|f| encode_client(f).unwrap())
        .collect();
    let expected: Vec<_> = frames.into_iter().map(DecodedFrame::Client).collect();
    for split in 0..=bytes.len() {
        let mut decoder = FrameDecoder::new(Direction::ClientToServer);
        let mut decoded = decoder.push(&bytes[..split]).unwrap();
        decoded.extend(decoder.push(&bytes[split..]).unwrap());
        assert_eq!(decoded, expected);
        assert_eq!(decoder.finish(), Ok(()));
    }
    let mut decoder = FrameDecoder::new(Direction::ClientToServer);
    let mut decoded = Vec::new();
    for byte in &bytes {
        decoded.extend(decoder.push(std::slice::from_ref(byte)).unwrap());
    }
    assert_eq!(decoded, expected);
    assert_eq!(decoder.finish(), Ok(()));
}

#[test]
fn client_decoder_rejects_zero_ids_trailing_data_and_reserved_bits() {
    let valid = encode_client(&Frame {
        request_id: 7,
        message: ClientMessage::Hello,
    })
    .unwrap();
    let mut zero_id = valid.clone();
    zero_id[8..16].fill(0);
    assert_eq!(decode_client(&zero_id), Err(CodecError::InvalidFormat));

    let mut trailing = valid.clone();
    trailing[16..20].copy_from_slice(&1u32.to_be_bytes());
    trailing.push(0);
    assert_eq!(decode_client(&trailing), Err(CodecError::InvalidFormat));

    let mut edit = encode_client(&Frame {
        request_id: 8,
        message: ClientMessage::Edit {
            base_revision: 0,
            operation: operation(Kind::Insert, "x"),
        },
    })
    .unwrap();
    edit[29] = 1; // first reserved operation byte
    assert_eq!(decode_client(&edit), Err(CodecError::InvalidFormat));
}

#[test]
fn stream_server_and_eof() {
    let frame = Frame {
        request_id: 0,
        message: ServerMessage::Cursor {
            client_id: 4,
            revision: 2,
            position: 8,
        },
    };
    let bytes = encode_server(&frame).unwrap();
    let mut decoder = FrameDecoder::new(Direction::ServerToClient);
    assert_eq!(
        decoder.push(&bytes).unwrap(),
        vec![DecodedFrame::Server(frame)]
    );
    assert_eq!(decoder.finish(), Ok(()));
    assert_eq!(
        FrameDecoder::new(Direction::ServerToClient).finish(),
        Ok(())
    );
    for end in [1, HEADER_BYTES - 1, HEADER_BYTES, bytes.len() - 1] {
        let mut decoder = FrameDecoder::new(Direction::ServerToClient);
        assert!(decoder.push(&bytes[..end]).unwrap().is_empty());
        assert_eq!(decoder.finish(), Err(CodecError::Incomplete));
    }
}
#[test]
fn wire_size_constants_match_layouts() {
    assert_eq!(HEADER_BYTES, 20);
    assert_eq!(
        EDIT_FIXED_BYTES + EDIT_FRAME_MAX_TEXT_BYTES,
        PROTOCOL_MAX_PAYLOAD_BYTES
    );
    assert_eq!(
        UPDATE_FIXED_BYTES + PROTOCOL_MAX_EDIT_TEXT_BYTES,
        PROTOCOL_MAX_PAYLOAD_BYTES
    );
    assert_eq!(
        WELCOME_FIXED_BYTES + PROTOCOL_MAX_WELCOME_DOC_BYTES,
        PROTOCOL_MAX_PAYLOAD_BYTES
    );
    assert_eq!(
        SNAPSHOT_FIXED_BYTES + PROTOCOL_MAX_SNAPSHOT_DOC_BYTES,
        PROTOCOL_MAX_PAYLOAD_BYTES
    );
    assert_eq!(
        HEADER_BYTES + PROTOCOL_MAX_PAYLOAD_BYTES,
        PROTOCOL_MAX_FRAME_BYTES
    );
}

#[test]
fn maximum_accepted_edit_and_update_round_trip() {
    let text = "x".repeat(PROTOCOL_MAX_EDIT_TEXT_BYTES);
    let op = Operation {
        kind: Kind::Insert,
        start: 0,
        end: 0,
        text,
    };
    let edit = Frame {
        request_id: 1,
        message: ClientMessage::Edit {
            base_revision: 0,
            operation: op.clone(),
        },
    };
    let encoded = encode_client(&edit).unwrap();
    assert_eq!(
        encoded.len(),
        HEADER_BYTES + EDIT_FIXED_BYTES + PROTOCOL_MAX_EDIT_TEXT_BYTES
    );
    assert_eq!(decode_client(&encoded).unwrap(), edit);

    let update = Frame {
        request_id: 0,
        message: ServerMessage::Update {
            origin_client_id: 1,
            base_revision: 4,
            new_revision: 5,
            operation: op,
        },
    };
    let encoded = encode_server(&update).unwrap();
    assert_eq!(encoded.len(), PROTOCOL_MAX_FRAME_BYTES);
    assert_eq!(decode_server(&encoded).unwrap(), update);
    let mut decoder = FrameDecoder::new(Direction::ServerToClient);
    let mut frames = Vec::new();
    for chunk in encoded.chunks(4093) {
        frames.extend(decoder.push(chunk).unwrap());
    }
    assert_eq!(frames, vec![DecodedFrame::Server(update)]);
    assert_eq!(decoder.finish(), Ok(()));
}

#[test]
fn maximum_welcome_and_snapshot_round_trip() {
    for (message, expected_fixed) in [
        (
            ServerMessage::Welcome {
                client_id: 1,
                revision: 0,
                document: "w".repeat(PROTOCOL_MAX_WELCOME_DOC_BYTES),
            },
            WELCOME_FIXED_BYTES,
        ),
        (
            ServerMessage::Snapshot {
                revision: 9,
                document: "s".repeat(PROTOCOL_MAX_SNAPSHOT_DOC_BYTES),
            },
            SNAPSHOT_FIXED_BYTES,
        ),
    ] {
        let frame = Frame {
            request_id: 2,
            message,
        };
        let encoded = encode_server(&frame).unwrap();
        assert_eq!(encoded.len(), PROTOCOL_MAX_FRAME_BYTES);
        assert_eq!(
            &encoded[16..20],
            &(PROTOCOL_MAX_PAYLOAD_BYTES as u32).to_be_bytes()
        );
        assert_eq!(decode_server(&encoded).unwrap(), frame);
        assert_eq!(
            encoded.len() - HEADER_BYTES - expected_fixed,
            PROTOCOL_MAX_PAYLOAD_BYTES - expected_fixed
        );
    }
}

#[test]
fn full_width_wire_integers_round_trip() {
    let frame = Frame {
        request_id: u64::MAX,
        message: ClientMessage::Cursor {
            revision: u64::MAX,
            position: u64::MAX,
        },
    };
    let bytes = encode_client(&frame).unwrap();
    assert_eq!(&bytes[8..16], &[0xff; 8]);
    assert_eq!(&bytes[20..36], &[0xff; 16]);
    assert_eq!(decode_client(&bytes).unwrap(), frame);
}

#[test]
fn unicode_and_line_endings_preserve_exact_bytes() {
    let text = "é中e\u{301}\r\n\n";
    let frame = Frame {
        request_id: 1,
        message: ClientMessage::Edit {
            base_revision: 0,
            operation: operation(Kind::Replace, text),
        },
    };
    let bytes = encode_client(&frame).unwrap();
    assert_eq!(&bytes[48..52], &(text.len() as u32).to_be_bytes());
    assert_eq!(&bytes[52..], text.as_bytes());
    assert_eq!(decode_client(&bytes).unwrap(), frame);
}
