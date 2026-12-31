use clementine::{
    cursor,
    engine::{Kind::*, *},
    keymap::*,
    text_position,
};

fn op(kind: Kind, start: usize, end: usize, payload: &[u8], revision: u64) -> Edit<'_> {
    Edit {
        kind,
        start,
        end,
        payload,
        client_id: 4,
        request_id: 9,
        base_revision: revision,
    }
}

#[test]
fn revisions_and_failure_atomicity() {
    let mut doc = Document::from_bytes("aé".as_bytes()).unwrap();
    let accepted = doc.apply(&op(Insert, 1, 1, b"!", 0)).unwrap();
    assert!(accepted.changed);
    assert_eq!(accepted.new_revision, 1);
    assert_eq!(
        doc.apply(&op(Delete, 0, 1, b"", 0)),
        Err(Error::StaleRevision)
    );
    assert_eq!(doc.apply(&op(Delete, 2, 3, b"", 1)), Err(Error::Utf8));
    assert_eq!(doc.apply(&op(Insert, 0, 1, b"x", 1)), Err(Error::InvalidOp));
    assert_eq!(doc.apply(&op(Replace, 0, 1, &[0], 1)), Err(Error::Nul));
    assert_eq!(doc.serialize(), "a!é");
    assert_eq!(doc.revision(), 1);
    let noop = doc.apply(&op(Insert, 0, 0, b"", 1)).unwrap();
    assert!(!noop.changed);
    assert_eq!(doc.revision(), 1);
}

#[test]
fn mapping_affinities_and_limits() {
    let insert = op(Insert, 2, 2, b"abc", 0);
    assert_eq!(map_cursor(&insert, 5, 2, Affinity::Left), Ok(2));
    assert_eq!(map_cursor(&insert, 5, 2, Affinity::Right), Ok(5));
    let replace = op(Replace, 2, 5, b"ab", 0);
    assert_eq!(map_cursor(&replace, 8, 3, Affinity::Left), Ok(2));
    assert_eq!(map_cursor(&replace, 8, 3, Affinity::Right), Ok(4));
    assert_eq!(map_cursor(&replace, 8, 8, Affinity::Right), Ok(7));
    let huge = vec![b'x'; MAX_PAYLOAD + 1];
    let mut doc = Document::new();
    assert_eq!(doc.apply(&op(Insert, 0, 0, &huge, 0)), Err(Error::Limit));
    assert!(doc.is_empty());
}

#[test]
fn positions_and_vertical_clamping() {
    let s = "abc\né\n中x";
    assert_eq!(
        text_position::from_offset(s.as_bytes(), 6, false),
        Ok((1, 2))
    );
    assert_eq!(
        text_position::from_offset(s.as_bytes(), 6, true),
        Ok((1, 1))
    );
    assert!(text_position::from_offset(s.as_bytes(), 5, false).is_err());
    assert_eq!(cursor::vertical(s, 3, true), 6);
    assert_eq!(cursor::vertical(s, 6, true), 7);
    assert_eq!(cursor::previous(s, 6), 4);
    assert_eq!(cursor::next(s, 4), 6);
    assert_eq!(cursor::vertical("abcd\né", 1, true), 5);
}

#[test]
fn modal_translation() {
    assert_eq!(translate(Mode::Normal, Key::Char(b'i')), Action::InsertMode);
    assert_eq!(translate(Mode::Normal, Key::Char(b'q')), Action::None);
    assert_eq!(translate(Mode::Insert, Key::Char(0xc3)), Action::None);
    assert_eq!(
        translate(Mode::Insert, Key::Backspace),
        Action::DeleteBackward
    );
    assert_eq!(translate(Mode::Command, Key::Escape), Action::Cancel);
    for mode in [Mode::Normal, Mode::Insert, Mode::Command] {
        assert_eq!(translate(mode, Key::Resize), Action::Resize);
    }
}
