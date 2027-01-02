use clementine::engine::{Document, Edit, Error, Kind};
use clementine::remote_cursors::RemoteCursors;

const INITIAL: &str = "seed\r\nαβγ\n";

#[derive(Clone, Copy)]
struct Change<'a> {
    kind: Kind,
    start: usize,
    end: usize,
    text: &'a str,
}

impl<'a> Change<'a> {
    fn edit(self, revision: u64, origin: u64) -> Edit<'a> {
        Edit {
            kind: self.kind,
            start: self.start,
            end: self.end,
            payload: self.text.as_bytes(),
            client_id: origin,
            request_id: 1,
            base_revision: revision,
        }
    }
}

// A snapshot resets Document's internal revision. Track the session revision
// separately, as a client must do after installing a snapshot.
struct Replica {
    id: u64,
    doc: Document,
    revision: u64,
    cursors: RemoteCursors,
    local_cursor: usize,
}

#[derive(Debug, PartialEq, Eq)]
enum Applied {
    Yes,
    Resync,
}

impl Replica {
    fn snapshot(id: u64, text: &str, revision: u64) -> Self {
        Self {
            id,
            doc: Document::from_bytes(text.as_bytes()).unwrap(),
            revision,
            cursors: RemoteCursors::default(),
            local_cursor: 0,
        }
    }

    fn state(&self) -> (String, u64) {
        (self.doc.serialize(), self.revision)
    }

    fn cursor(&mut self, client: u64, position: usize) {
        self.cursors.on_cursor_at_revision(
            self.id,
            &self.doc.serialize(),
            self.revision,
            client,
            self.revision,
            position as u64,
        );
    }

    fn positions(&self) -> Vec<(u64, usize)> {
        self.cursors
            .iter()
            .map(|(&id, cursor)| (id, cursor.position))
            .collect()
    }

    fn update(&mut self, origin: u64, base: u64, next: u64, change: Change<'_>) -> Applied {
        if base != self.revision || base.checked_add(1) != Some(next) {
            return Applied::Resync;
        }
        let mut cursors = self.cursors.clone();
        let mut local_cursor = self.local_cursor;
        if cursors
            .on_update(
                self.id,
                self.doc.len(),
                origin,
                &change.edit(self.doc.revision(), origin),
                &mut local_cursor,
            )
            .is_err()
        {
            return Applied::Resync;
        }
        match self.doc.apply(&change.edit(self.doc.revision(), origin)) {
            Ok(accepted) if accepted.changed => {
                self.cursors = cursors;
                self.local_cursor = local_cursor;
                self.revision = next;
                Applied::Yes
            }
            _ => Applied::Resync,
        }
    }

    fn install(&mut self, text: &str, revision: u64) {
        assert!(revision >= self.revision);
        let doc = Document::from_bytes(text.as_bytes()).unwrap();
        self.cursors.on_snapshot(text, &mut self.local_cursor);
        self.doc = doc;
        self.revision = revision;
    }
}

fn change(kind: Kind, start: usize, end: usize, text: &str) -> Change<'_> {
    Change {
        kind,
        start,
        end,
        text,
    }
}

fn assert_matches(replica: &Replica, authority: &Document) {
    assert_eq!(
        replica.state(),
        (authority.serialize(), authority.revision())
    );
}

#[test]
fn reconnect_after_mixed_edits_restores_replicas_and_cursors() {
    use Kind::{Delete, Insert, Replace};

    let mut authority = Document::from_bytes(INITIAL.as_bytes()).unwrap();
    let mut a = Replica::snapshot(1, INITIAL, 0);
    let mut old_b = Replica::snapshot(2, INITIAL, 0);
    a.cursor(2, 8);
    old_b.cursor(1, 4);
    assert_eq!(a.positions(), vec![(2, 8)]);
    assert_eq!(old_b.positions(), vec![(1, 4)]);
    let old_revision = old_b.revision;

    // Apply the participant-left state transition to A. Keep B's old state
    // separately to exercise recovery after a gap.
    a.cursors.on_client_left(old_b.id);
    assert!(a.positions().is_empty());
    assert_eq!(a.state(), (INITIAL.to_owned(), 0));

    let steps = [
        (change(Insert, 0, 0, "!"), "!seed\r\nαβγ\n"),
        (change(Insert, 9, 9, "中"), "!seed\r\nα中βγ\n"),
        (
            change(Insert, 17, 17, "e\u{301}\n"),
            "!seed\r\nα中βγ\ne\u{301}\n",
        ),
        (change(Replace, 6, 7, "\nX"), "!seed\r\nXα中βγ\ne\u{301}\n"),
        (change(Delete, 6, 10, ""), "!seed\r中βγ\ne\u{301}\n"),
        (change(Replace, 6, 11, "z"), "!seed\rzγ\ne\u{301}\n"),
        (change(Replace, 6, 7, "猫犬"), "!seed\r猫犬γ\ne\u{301}\n"),
        (change(Insert, 12, 12, "\n"), "!seed\r猫犬\nγ\ne\u{301}\n"),
    ];
    for (index, (edit, expected)) in steps.iter().copied().enumerate() {
        let base = authority.revision();
        let accepted = authority.apply(&edit.edit(base, a.id)).unwrap();
        assert!(accepted.changed);
        assert_eq!(accepted.new_revision, index as u64 + 1);
        assert_eq!(authority.serialize(), expected);
        assert_eq!(
            a.update(a.id, base, accepted.new_revision, edit),
            Applied::Yes
        );
        assert_matches(&a, &authority);
    }
    let latest = authority.revision();
    let text = authority.serialize();
    let noop = change(Insert, 0, 0, "");
    let accepted = authority.apply(&noop.edit(latest, a.id)).unwrap();
    assert!(!accepted.changed);
    assert_eq!(accepted.new_revision, latest);
    assert_eq!(authority.serialize(), text);
    a.local_cursor = text.len();
    assert!(a.positions().is_empty());

    let mut b2 = Replica::snapshot(3, &text, latest);
    assert_ne!(b2.id, old_b.id);
    assert_ne!(b2.id, 0);
    assert_matches(&b2, &authority);
    assert!(b2.positions().is_empty());

    let stale = change(Insert, 0, 0, "old");
    assert_eq!(
        authority.apply(&stale.edit(old_revision, b2.id)),
        Err(Error::StaleRevision)
    );
    assert_matches(&a, &authority);
    assert_matches(&b2, &authority);

    // Installing a current snapshot also clears cursors on an existing replica.
    b2.cursor(a.id, 4);
    assert_eq!(b2.positions(), vec![(a.id, 4)]);
    b2.install(&text, latest);
    assert!(b2.positions().is_empty());

    let last = steps.last().unwrap().0;
    assert_eq!(
        old_b.update(a.id, latest - 1, latest, last),
        Applied::Resync
    );
    assert_eq!(old_b.state(), (INITIAL.to_owned(), old_revision));
    assert_eq!(old_b.positions(), vec![(a.id, 4)]);
    old_b.local_cursor = 8;
    old_b.install(&text, latest);
    assert!(old_b.positions().is_empty());
    assert!(text.is_char_boundary(old_b.local_cursor));
    assert_matches(&old_b, &authority);

    let edit = change(Insert, text.len(), text.len(), "終");
    let accepted = authority.apply(&edit.edit(latest, b2.id)).unwrap();
    assert!(accepted.changed);
    let origin = b2.id;
    for replica in [&mut a, &mut b2, &mut old_b] {
        assert_eq!(
            replica.update(origin, latest, accepted.new_revision, edit),
            Applied::Yes
        );
        assert_matches(replica, &authority);
    }
    a.cursor(b2.id, text.len());
    assert_eq!(a.positions(), vec![(b2.id, text.len())]);
}

#[test]
fn cursor_state_ignores_stale_positions_and_clamps_on_snapshot() {
    let mut replica = Replica::snapshot(3, "αβ", 8);
    replica.cursor(1, 2);
    replica.cursors.on_cursor_at_revision(3, "αβ", 8, 2, 7, 0);
    replica.cursors.on_cursor_at_revision(3, "αβ", 8, 2, 8, 1);
    replica.cursors.on_cursor_at_revision(3, "αβ", 8, 2, 8, 5);
    assert_eq!(replica.positions(), vec![(1, 2)]);

    replica.cursors.on_client_left(1);
    replica.cursors.on_client_left(1);
    assert!(replica.positions().is_empty());
    replica.cursor(2, 4);
    replica.local_cursor = 3;
    replica.install("猫", 10);
    assert!(replica.positions().is_empty());
    assert_eq!(replica.local_cursor, 3);
    replica.local_cursor = 2;
    replica.install("猫", 10);
    assert_eq!(replica.local_cursor, 0);
    replica.local_cursor = 99;
    replica.install("猫", 10);
    assert_eq!(replica.local_cursor, 3);
}
