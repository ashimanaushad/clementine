use clementine::cursor_layout::{display_row, local_cursor_position, remote_overlays, Viewport};
use clementine::engine::{Document, Edit, Kind};
use clementine::keymap::Mode;
use clementine::remote_cursors::RemoteCursors;

fn edit(kind: Kind, start: usize, end: usize, payload: &[u8]) -> Edit<'_> {
    Edit {
        kind,
        start,
        end,
        payload,
        client_id: 1,
        request_id: 1,
        base_revision: 0,
    }
}

fn positions(cursors: &RemoteCursors) -> Vec<(u64, usize)> {
    cursors.iter().map(|(&id, c)| (id, c.position)).collect()
}

#[test]
fn updates_validate_and_leave_local_independent() {
    let doc = Document::from_bytes("é中\nx".as_bytes()).unwrap();
    let mut cursors = RemoteCursors::default();
    let local = 2;
    cursors.on_cursor(1, &doc, 4, 0, 5);
    cursors.on_cursor(1, &doc, 2, 0, 2);
    cursors.on_cursor(1, &doc, 2, 0, 6);
    for (id, revision, pos) in [
        (1, 0, 0),
        (0, 0, 0),
        (3, 1, 0),
        (3, 0, 8),
        (3, 0, 1),
        (2, 0, 3),
    ] {
        cursors.on_cursor(1, &doc, id, revision, pos);
    }
    assert_eq!(positions(&cursors), vec![(2, 6), (4, 5)]);
    assert_eq!(local, 2);
    let moved_local = 0;
    assert_eq!(moved_local, 0);
    assert_eq!(positions(&cursors), vec![(2, 6), (4, 5)]);
    cursors.on_client_left(99);
    cursors.on_client_left(2);
    assert_eq!(positions(&cursors), vec![(4, 5)]);
}

#[test]
fn mapping_uses_origin_affinity_and_old_length() {
    let cases = [
        (edit(Kind::Insert, 2, 2, "中".as_bytes()), 2, 2, 5),
        (edit(Kind::Insert, 0, 0, "é".as_bytes()), 2, 4, 4),
        (edit(Kind::Insert, 4, 4, b"x"), 2, 2, 2),
        (edit(Kind::Delete, 0, 2, b""), 5, 3, 3),
        (edit(Kind::Delete, 2, 5, b""), 3, 2, 2),
        (edit(Kind::Delete, 3, 5, b""), 2, 2, 2),
        (edit(Kind::Replace, 1, 5, b"x"), 3, 1, 2),
        (edit(Kind::Replace, 1, 3, "中".as_bytes()), 5, 6, 6),
        (edit(Kind::Replace, 1, 3, b"x"), 3, 2, 2),
    ];
    for (op, position, left, right) in cases {
        let doc = Document::from_bytes(b"abcdef").unwrap();
        let mut cursors = RemoteCursors::default();
        cursors.on_cursor(1, &doc, 2, 0, position);
        cursors.on_cursor(1, &doc, 3, 0, position);
        let mut local = position as usize;
        cursors.on_update(1, 6, 2, &op, &mut local).unwrap();
        assert_eq!(local, left);
        assert_eq!(positions(&cursors), vec![(2, right), (3, left)]);
    }
    let doc = Document::from_bytes("é中x".as_bytes()).unwrap();
    let mut cursors = RemoteCursors::default();
    cursors.on_cursor(1, &doc, 2, 0, 5);
    let mut local = 2;
    cursors
        .on_update(1, doc.len(), 1, &edit(Kind::Delete, 0, 5, b""), &mut local)
        .unwrap();
    assert_eq!((local, positions(&cursors)), (0, vec![(2, 0)]));
    let before = cursors.clone();
    assert!(cursors
        .on_update(1, 0, 1, &edit(Kind::Delete, 0, 1, b""), &mut local)
        .is_err());
    assert_eq!(cursors, before);
    assert_eq!(local, 0);
}

#[test]
fn snapshot_clears_and_clamps_at_utf8_boundary() {
    let doc = Document::from_bytes(b"abcdef").unwrap();
    let mut cursors = RemoteCursors::default();
    cursors.on_cursor(1, &doc, 2, 0, 4);
    let mut local = 3;
    cursors.on_snapshot("é中", &mut local);
    assert_eq!(local, 2);
    assert!(positions(&cursors).is_empty());
    local = 99;
    cursors.on_snapshot("é", &mut local);
    assert_eq!(local, 2);
    cursors.on_cursor_at_revision(1, "é", 7, 2, 7, 0);
    assert_eq!(positions(&cursors), vec![(2, 0)]);
}

#[test]
fn overlays_are_clipped_utf8_safe_and_deterministic() {
    let text = "éx\r\n\n猫\n";
    let doc = Document::from_bytes(text.as_bytes()).unwrap();
    let mut cursors = RemoteCursors::default();
    for (id, pos) in [
        (8, 0),
        (3, 0),
        (4, 0),
        (5, 3),
        (6, 4),
        (7, 5),
        (9, 6),
        (10, 9),
        (11, 10),
    ] {
        cursors.on_cursor(1, &doc, id, 0, pos);
    }
    let viewport = Viewport {
        top: 0,
        height: 8,
        width: 12,
    };
    let overlays = remote_overlays(text, &cursors, viewport);
    let cells: Vec<_> = overlays
        .iter()
        .map(|o| (o.client_id, o.screen_row, o.column, o.glyph))
        .collect();
    assert_eq!(
        cells,
        vec![
            (3, 3, 0, "é"),
            (5, 3, 3, " "),
            (7, 4, 0, " "),
            (9, 5, 0, "猫"),
            (10, 5, 3, " "),
            (11, 6, 0, " ")
        ]
    );
    assert_eq!(display_row("éx\r", true), "éx");
    assert_eq!(display_row("x\r", false), "x\r");
    assert_eq!(
        local_cursor_position(text, 0, viewport, Mode::Normal, ""),
        Some((3, 0))
    );
    assert_eq!(
        local_cursor_position(text, 9, viewport, Mode::Normal, ""),
        Some((5, 3))
    );
    assert_eq!(
        local_cursor_position(text, 0, viewport, Mode::Command, "abc"),
        Some((7, 4))
    );
    let scrolled = Viewport {
        top: 1,
        height: 6,
        width: 12,
    };
    assert!(remote_overlays(text, &cursors, scrolled)
        .iter()
        .all(|o| (3..5).contains(&o.screen_row)));
    let narrow = Viewport {
        top: 0,
        height: 8,
        width: 2,
    };
    assert!(remote_overlays(text, &cursors, narrow)
        .iter()
        .all(|o| o.column == 0 && o.glyph == " "));
    for (height, width) in [(4, 80), (8, 1), (0, 0)] {
        let tiny = Viewport {
            top: 0,
            height,
            width,
        };
        assert!(remote_overlays(text, &cursors, tiny).is_empty());
        assert_eq!(local_cursor_position(text, 0, tiny, Mode::Normal, ""), None);
    }
    let empty = Document::new();
    let mut cursors = RemoteCursors::default();
    cursors.on_cursor(1, &empty, 2, 0, 0);
    assert_eq!(remote_overlays("", &cursors, viewport)[0].glyph, " ");
}

#[test]
fn control_characters_are_not_reprinted_as_overlays() {
    let text = "a\tb\rc";
    let doc = Document::from_bytes(text.as_bytes()).unwrap();
    let mut cursors = RemoteCursors::default();
    cursors.on_cursor(1, &doc, 2, 0, 1);
    cursors.on_cursor(1, &doc, 3, 0, 3);
    let viewport = Viewport {
        top: 0,
        height: 8,
        width: 12,
    };
    assert!(remote_overlays(text, &cursors, viewport).is_empty());
}

#[test]
fn insertion_at_local_origin_moves_only_that_cursor() {
    let doc = Document::from_bytes("éx".as_bytes()).unwrap();
    let mut cursors = RemoteCursors::default();
    cursors.on_cursor(1, &doc, 2, 0, 2);
    let mut local = 2;
    cursors
        .on_update(
            1,
            doc.len(),
            1,
            &edit(Kind::Insert, 2, 2, "中".as_bytes()),
            &mut local,
        )
        .unwrap();
    assert_eq!(local, 5);
    assert_eq!(positions(&cursors), vec![(2, 2)]);
}
