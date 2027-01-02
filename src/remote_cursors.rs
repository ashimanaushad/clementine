//! Per-client cursor positions, separate from document contents.
use std::collections::BTreeMap;

use crate::engine::{self, Affinity, Document, Edit};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct CursorState {
    pub position: usize,
}

#[derive(Debug, Default, Clone, PartialEq, Eq)]
pub struct RemoteCursors {
    cursors: BTreeMap<u64, CursorState>,
}

impl RemoteCursors {
    pub fn iter(&self) -> impl Iterator<Item = (&u64, &CursorState)> {
        self.cursors.iter()
    }

    /// Accept a cursor against a document whose revision is the wire revision.
    pub fn on_cursor(
        &mut self,
        self_id: u64,
        local_doc: &Document,
        client_id: u64,
        revision: u64,
        position: u64,
    ) {
        self.on_cursor_at_revision(
            self_id,
            &local_doc.serialize(),
            local_doc.revision(),
            client_id,
            revision,
            position,
        );
    }

    /// Use the separately tracked wire revision when a snapshot has reset the
    /// local Document's internal revision.
    pub fn on_cursor_at_revision(
        &mut self,
        self_id: u64,
        text: &str,
        local_revision: u64,
        client_id: u64,
        revision: u64,
        position: u64,
    ) {
        if client_id == 0 || client_id == self_id || revision != local_revision {
            return;
        }
        let Ok(position) = usize::try_from(position) else {
            return;
        };
        if position <= text.len() && text.is_char_boundary(position) {
            self.cursors.insert(client_id, CursorState { position });
        }
    }

    /// Map all positions using the pre-edit length. Call before applying the
    /// edit, and commit this state only if the document accepts the edit.
    pub fn on_update(
        &mut self,
        self_id: u64,
        old_length: usize,
        origin_id: u64,
        op: &Edit<'_>,
        local_cursor: &mut usize,
    ) -> Result<(), engine::Error> {
        let affinity = |id| {
            if id == origin_id {
                Affinity::Right
            } else {
                Affinity::Left
            }
        };
        let local = engine::map_cursor(op, old_length, *local_cursor, affinity(self_id))?;
        let mut mapped = self.cursors.clone();
        for (&id, cursor) in &mut mapped {
            cursor.position = engine::map_cursor(op, old_length, cursor.position, affinity(id))?;
        }
        self.cursors = mapped;
        *local_cursor = local;
        Ok(())
    }

    pub fn on_snapshot(&mut self, new_text: &str, local_cursor: &mut usize) {
        self.cursors.clear();
        *local_cursor = (*local_cursor).min(new_text.len());
        while !new_text.is_char_boundary(*local_cursor) {
            *local_cursor -= 1;
        }
    }

    pub fn on_client_left(&mut self, client_id: u64) {
        self.cursors.remove(&client_id);
    }
}
