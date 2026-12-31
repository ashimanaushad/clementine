//! Document synchronization state for a single-threaded session.

use std::collections::BTreeSet;

use crate::engine::{Document, Edit, Error as EditError};
use crate::protocol::{
    ClientMessage, ErrorCode, Frame, ServerMessage, PROTOCOL_MAX_EDIT_TEXT_BYTES,
    PROTOCOL_MAX_SNAPSHOT_DOC_BYTES, PROTOCOL_MAX_WELCOME_DOC_BYTES,
};

/// Destination of a session message.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Audience {
    Client(u64),
    Joined,
    PeersOf(u64),
}

/// A message and its intended recipients.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Delivery {
    pub audience: Audience,
    pub frame: Frame<ServerMessage>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SessionError {
    ClientIdExhausted,
    DocumentTooLarge,
    UnknownClient,
    AlreadyJoined,
}

/// Owns the authoritative document and the IDs of joined clients.
#[derive(Debug)]
pub struct Session {
    document: Document,
    clients: BTreeSet<u64>,
    next_id: Option<u64>,
}

impl Default for Session {
    fn default() -> Self {
        Self::new(Document::new())
    }
}

impl Session {
    pub fn new(document: Document) -> Self {
        Self {
            document,
            clients: BTreeSet::new(),
            next_id: Some(1),
        }
    }

    pub fn document(&self) -> &Document {
        &self.document
    }

    pub fn join(&mut self, request_id: u64) -> Result<(u64, Delivery), SessionError> {
        if self.document.len() > PROTOCOL_MAX_WELCOME_DOC_BYTES {
            return Err(SessionError::DocumentTooLarge);
        }
        let id = self.next_id.ok_or(SessionError::ClientIdExhausted)?;
        self.next_id = id.checked_add(1);
        self.clients.insert(id);
        let welcome = Self::reply(
            id,
            request_id,
            ServerMessage::Welcome {
                client_id: id,
                revision: self.document.revision(),
                document: self.document.serialize(),
            },
        );
        Ok((id, welcome))
    }

    pub fn leave(&mut self, id: u64) -> Option<Delivery> {
        self.clients.remove(&id).then(|| Delivery {
            audience: Audience::Joined,
            frame: Frame {
                request_id: 0,
                message: ServerMessage::ClientLeft { client_id: id },
            },
        })
    }

    pub fn dispatch(
        &mut self,
        id: u64,
        frame: Frame<ClientMessage>,
    ) -> Result<Vec<Delivery>, SessionError> {
        if !self.clients.contains(&id) {
            return Err(SessionError::UnknownClient);
        }
        let request_id = frame.request_id;
        let mut deliveries = Vec::new();
        match frame.message {
            ClientMessage::Hello => return Err(SessionError::AlreadyJoined),
            ClientMessage::Leave => {
                deliveries.extend(self.leave(id));
            }
            ClientMessage::ResyncRequest => {
                if self.document.len() > PROTOCOL_MAX_SNAPSHOT_DOC_BYTES {
                    deliveries.push(Self::reply(
                        id,
                        request_id,
                        ServerMessage::Error {
                            code: ErrorCode::LimitExceeded,
                            supported_version: crate::protocol::PROTOCOL_VERSION,
                        },
                    ));
                } else {
                    deliveries.push(Self::reply(
                        id,
                        request_id,
                        ServerMessage::Snapshot {
                            revision: self.document.revision(),
                            document: self.document.serialize(),
                        },
                    ));
                }
            }
            ClientMessage::Cursor { revision, position } => {
                let valid = revision == self.document.revision()
                    && usize::try_from(position)
                        .ok()
                        .is_some_and(|pos| self.document.serialize().is_char_boundary(pos));
                if valid {
                    deliveries.push(Delivery {
                        audience: Audience::PeersOf(id),
                        frame: Frame {
                            request_id: 0,
                            message: ServerMessage::Cursor {
                                client_id: id,
                                revision,
                                position,
                            },
                        },
                    });
                }
            }
            ClientMessage::Edit {
                base_revision,
                operation,
            } => {
                let result = if operation.text.len() > PROTOCOL_MAX_EDIT_TEXT_BYTES {
                    Err(EditError::Limit)
                } else if let (Ok(start), Ok(end)) = (
                    usize::try_from(operation.start),
                    usize::try_from(operation.end),
                ) {
                    self.document.apply(&Edit {
                        kind: operation.kind,
                        start,
                        end,
                        payload: operation.text.as_bytes(),
                        client_id: id,
                        request_id,
                        base_revision,
                    })
                } else {
                    Err(EditError::Range)
                };
                match result {
                    Ok(accepted) => {
                        deliveries.push(Self::reply(
                            id,
                            request_id,
                            ServerMessage::EditOk {
                                revision: accepted.new_revision,
                                changed: accepted.changed,
                            },
                        ));
                        if accepted.changed {
                            deliveries.push(Delivery {
                                audience: Audience::Joined,
                                frame: Frame {
                                    request_id: 0,
                                    message: ServerMessage::Update {
                                        origin_client_id: id,
                                        base_revision,
                                        new_revision: accepted.new_revision,
                                        operation,
                                    },
                                },
                            });
                        }
                    }
                    Err(error) => deliveries.push(Self::reply(
                        id,
                        request_id,
                        ServerMessage::EditRejected {
                            code: error.into(),
                            current_revision: self.document.revision(),
                        },
                    )),
                }
            }
        }
        Ok(deliveries)
    }

    fn reply(id: u64, request_id: u64, message: ServerMessage) -> Delivery {
        Delivery {
            audience: Audience::Client(id),
            frame: Frame {
                request_id,
                message,
            },
        }
    }
}
