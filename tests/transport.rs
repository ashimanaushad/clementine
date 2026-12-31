use clementine::engine::Kind;
use clementine::protocol::{
    decode_client, decode_server, encode_client, encode_server, ClientMessage, Frame, Operation,
    ServerMessage,
};
use clementine::transport::{read_full, write_full, ReadStatus, TransportError, WriteStatus};
use std::collections::VecDeque;
use std::io::{self, ErrorKind, Read, Write};

enum Step {
    Limit(usize),
    Error(ErrorKind),
    Zero,
    Over,
}

struct Reader<'a> {
    data: &'a [u8],
    steps: VecDeque<Step>,
    calls: usize,
}

impl Read for Reader<'_> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        self.calls += 1;
        let limit = match self.steps.pop_front() {
            Some(Step::Error(kind)) => return Err(kind.into()),
            Some(Step::Zero) => return Ok(0),
            Some(Step::Over) => return Ok(buf.len() + 1),
            Some(Step::Limit(n)) => n,
            None => usize::MAX,
        };
        let n = limit.min(buf.len()).min(self.data.len());
        buf[..n].copy_from_slice(&self.data[..n]);
        self.data = &self.data[n..];
        Ok(n)
    }
}

#[derive(Default)]
struct Writer {
    data: Vec<u8>,
    steps: VecDeque<Step>,
    calls: usize,
}

impl Write for Writer {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        self.calls += 1;
        let limit = match self.steps.pop_front() {
            Some(Step::Error(kind)) => return Err(kind.into()),
            Some(Step::Zero) => return Ok(0),
            Some(Step::Over) => return Ok(buf.len() + 1),
            Some(Step::Limit(n)) => n,
            None => usize::MAX,
        };
        let n = limit.min(buf.len());
        self.data.extend_from_slice(&buf[..n]);
        Ok(n)
    }

    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}

fn reader(data: &[u8], steps: Vec<Step>) -> Reader<'_> {
    Reader {
        data,
        steps: steps.into(),
        calls: 0,
    }
}

fn io_kind(error: TransportError) -> ErrorKind {
    match error {
        TransportError::Io(error) => error.kind(),
        other => panic!("expected I/O error, got {other}"),
    }
}

#[test]
fn empty_and_full_transfers() {
    let mut r = reader(b"abc", vec![]);
    let mut offset = 0;
    assert_eq!(
        read_full(&mut r, &mut [], &mut offset).unwrap(),
        ReadStatus::Complete
    );
    assert_eq!(r.calls, 0);
    let mut buf = [0; 3];
    assert_eq!(
        read_full(&mut r, &mut buf, &mut offset).unwrap(),
        ReadStatus::Complete
    );
    assert_eq!(&buf, b"abc");
    assert_eq!(r.calls, 1);
    let mut w = Writer::default();
    offset = 0;
    assert_eq!(
        write_full(&mut w, &[], &mut offset).unwrap(),
        WriteStatus::Complete
    );
    assert_eq!(w.calls, 0);
    assert_eq!(
        write_full(&mut w, b"abc", &mut offset).unwrap(),
        WriteStatus::Complete
    );
    assert_eq!(w.data, b"abc");
    assert_eq!(w.calls, 1);
}

#[test]
fn read_retries_and_resumes() {
    let mut r = reader(
        b"abcdef",
        vec![
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::Interrupted),
            Step::Limit(2),
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::WouldBlock),
            Step::Limit(1),
            Step::Limit(2),
        ],
    );
    let mut buf = [0; 6];
    let mut offset = 0;
    assert_eq!(
        read_full(&mut r, &mut buf, &mut offset).unwrap(),
        ReadStatus::WouldBlock
    );
    assert_eq!((offset, r.calls), (2, 6));
    assert_eq!(
        read_full(&mut r, &mut buf, &mut offset).unwrap(),
        ReadStatus::Complete
    );
    assert_eq!(&buf, b"abcdef");
    assert_eq!(offset, 6);
    let mut r = reader(b"x", vec![Step::Error(ErrorKind::WouldBlock)]);
    offset = 0;
    assert_eq!(
        read_full(&mut r, &mut [0], &mut offset).unwrap(),
        ReadStatus::WouldBlock
    );
    assert_eq!((offset, r.calls), (0, 1));
}

#[test]
fn eof_and_read_errors() {
    let mut offset = 0;
    assert_eq!(
        read_full(&mut reader(b"", vec![]), &mut [0; 4], &mut offset).unwrap(),
        ReadStatus::Eof
    );
    for length in [1, 2, 3] {
        let mut r = reader(&b"abc"[..length], vec![]);
        offset = 0;
        let error = read_full(&mut r, &mut [0; 4], &mut offset).unwrap_err();
        assert_eq!(io_kind(error), ErrorKind::UnexpectedEof);
        assert_eq!(offset, length);
    }
    for kind in [ErrorKind::ConnectionReset, ErrorKind::TimedOut] {
        let mut r = reader(b"abc", vec![Step::Limit(1), Step::Error(kind)]);
        offset = 0;
        assert_eq!(
            io_kind(read_full(&mut r, &mut [0; 3], &mut offset).unwrap_err()),
            kind
        );
        assert_eq!(offset, 1);
    }
    let mut r = reader(b"abc", vec![Step::Over]);
    offset = 0;
    assert!(matches!(
        read_full(&mut r, &mut [0; 3], &mut offset),
        Err(TransportError::InvalidTransferCount { .. })
    ));
    assert_eq!(offset, 0);
}

#[test]
fn write_retries_and_resumes() {
    let mut w = Writer {
        steps: vec![
            Step::Error(ErrorKind::WouldBlock),
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::Interrupted),
            Step::Limit(2),
            Step::Error(ErrorKind::Interrupted),
            Step::Error(ErrorKind::WouldBlock),
            Step::Limit(1),
            Step::Limit(2),
        ]
        .into(),
        ..Writer::default()
    };
    let mut offset = 0;
    assert_eq!(
        write_full(&mut w, b"abcdef", &mut offset).unwrap(),
        WriteStatus::WouldBlock
    );
    assert_eq!((offset, w.calls), (0, 1));
    assert_eq!(
        write_full(&mut w, b"abcdef", &mut offset).unwrap(),
        WriteStatus::WouldBlock
    );
    assert_eq!((offset, w.calls), (2, 7));
    assert_eq!(
        write_full(&mut w, b"abcdef", &mut offset).unwrap(),
        WriteStatus::Complete
    );
    assert_eq!(w.data, b"abcdef");
}

#[test]
fn write_errors_and_invalid_offsets() {
    for kind in [ErrorKind::BrokenPipe, ErrorKind::ConnectionReset] {
        let mut w = Writer {
            steps: vec![Step::Limit(1), Step::Error(kind)].into(),
            ..Writer::default()
        };
        let mut offset = 0;
        assert_eq!(
            io_kind(write_full(&mut w, b"abc", &mut offset).unwrap_err()),
            kind
        );
        assert_eq!(offset, 1);
    }
    let mut w = Writer {
        steps: vec![Step::Zero].into(),
        ..Writer::default()
    };
    let mut offset = 0;
    assert_eq!(
        io_kind(write_full(&mut w, b"abc", &mut offset).unwrap_err()),
        ErrorKind::WriteZero
    );
    w.steps.push_back(Step::Over);
    assert!(matches!(
        write_full(&mut w, b"abc", &mut offset),
        Err(TransportError::InvalidTransferCount { .. })
    ));
    offset = 4;
    assert!(matches!(
        write_full(&mut w, b"abc", &mut offset),
        Err(TransportError::InvalidOffset { .. })
    ));
    assert!(matches!(
        read_full(&mut reader(b"", vec![]), &mut [0; 3], &mut offset),
        Err(TransportError::InvalidOffset { .. })
    ));
}

#[test]
fn large_short_transfers() {
    let data = vec![42; 1_048_576];
    let mut w = Writer {
        steps: (0..data.len()).map(|_| Step::Limit(1)).collect(),
        ..Writer::default()
    };
    let mut offset = 0;
    assert_eq!(
        write_full(&mut w, &data, &mut offset).unwrap(),
        WriteStatus::Complete
    );
    assert_eq!(w.data, data);
    let mut r = reader(
        &data,
        (0..data.len().div_ceil(7))
            .map(|_| Step::Limit(7))
            .collect(),
    );
    let mut result = vec![0; data.len()];
    offset = 0;
    assert_eq!(
        read_full(&mut r, &mut result, &mut offset).unwrap(),
        ReadStatus::Complete
    );
    assert_eq!(result, data);
}

#[cfg(unix)]
#[test]
fn unix_pair_round_trips_coalesced_frames_and_large_data() {
    use std::os::unix::net::UnixStream;

    let hello = Frame {
        request_id: 1,
        message: ClientMessage::Hello,
    };
    let edit = Frame {
        request_id: 2,
        message: ClientMessage::Edit {
            base_revision: 0,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "hello".into(),
            },
        },
    };
    let update = Frame {
        request_id: 0,
        message: ServerMessage::Update {
            origin_client_id: 1,
            base_revision: 0,
            new_revision: 1,
            operation: Operation {
                kind: Kind::Insert,
                start: 0,
                end: 0,
                text: "hello".into(),
            },
        },
    };
    let frames = [
        encode_client(&hello).unwrap(),
        encode_client(&edit).unwrap(),
        encode_server(&update).unwrap(),
    ];
    let large = vec![17; 1_048_576];
    let (mut tx, mut rx) = UnixStream::pair().unwrap();
    let sender = std::thread::spawn(move || {
        let bytes: Vec<u8> = frames.into_iter().flatten().chain(large).collect();
        let mut offset = 0;
        assert_eq!(
            write_full(&mut tx, &bytes, &mut offset).unwrap(),
            WriteStatus::Complete
        );
    });
    let mut receive = |length| {
        let mut bytes = vec![0; length];
        let mut offset = 0;
        assert_eq!(
            read_full(&mut rx, &mut bytes, &mut offset).unwrap(),
            ReadStatus::Complete
        );
        bytes
    };
    assert_eq!(
        decode_client(&receive(encode_client(&hello).unwrap().len())).unwrap(),
        hello
    );
    assert_eq!(
        decode_client(&receive(encode_client(&edit).unwrap().len())).unwrap(),
        edit
    );
    assert_eq!(
        decode_server(&receive(encode_server(&update).unwrap().len())).unwrap(),
        update
    );
    assert!(receive(1_048_576).iter().all(|&byte| byte == 17));
    sender.join().unwrap();
    let mut offset = 0;
    assert_eq!(
        read_full(&mut rx, &mut [0; 1], &mut offset).unwrap(),
        ReadStatus::Eof
    );
}

#[cfg(unix)]
#[test]
fn unix_pair_truncation_and_closed_peer() {
    use std::os::unix::net::UnixStream;

    for length in [1, 19, 21, 25] {
        let (mut tx, mut rx) = UnixStream::pair().unwrap();
        tx.write_all(&vec![0; length]).unwrap();
        drop(tx);
        let mut offset = 0;
        assert_eq!(
            io_kind(read_full(&mut rx, &mut [0; 30], &mut offset).unwrap_err()),
            ErrorKind::UnexpectedEof
        );
        assert_eq!(offset, length);
    }
    let (mut tx, rx) = UnixStream::pair().unwrap();
    drop(rx);
    let mut offset = 0;
    let kind = io_kind(write_full(&mut tx, b"x", &mut offset).unwrap_err());
    assert!(matches!(
        kind,
        ErrorKind::BrokenPipe | ErrorKind::ConnectionReset
    ));
}

#[cfg(unix)]
#[test]
fn unix_nonblocking_resumes_without_duplication() {
    use std::os::unix::net::UnixStream;

    let (mut tx, mut rx) = UnixStream::pair().unwrap();
    rx.set_nonblocking(true).unwrap();
    let mut buf = [0; 6];
    let mut offset = 0;
    assert_eq!(
        read_full(&mut rx, &mut buf, &mut offset).unwrap(),
        ReadStatus::WouldBlock
    );
    tx.write_all(b"abc").unwrap();
    assert_eq!(
        read_full(&mut rx, &mut buf, &mut offset).unwrap(),
        ReadStatus::WouldBlock
    );
    assert_eq!(offset, 3);
    tx.write_all(b"def").unwrap();
    assert_eq!(
        read_full(&mut rx, &mut buf, &mut offset).unwrap(),
        ReadStatus::Complete
    );
    assert_eq!(&buf, b"abcdef");
}
