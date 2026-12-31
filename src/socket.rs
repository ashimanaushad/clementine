//! Ownership of an existing Unix session listener.

use std::os::unix::net::UnixListener;

/// Owns a listener for the lifetime of a session.
///
/// Dropping the guard closes the listener. The filesystem socket path is
/// managed separately and is not removed by this type.
#[derive(Debug)]
pub struct SocketGuard {
    listener: UnixListener,
}

impl SocketGuard {
    /// Take ownership of an already-created listener.
    pub fn new(listener: UnixListener) -> Self {
        Self { listener }
    }

    /// Borrow the listener for accepting connections or configuring I/O.
    pub fn listener(&self) -> &UnixListener {
        &self.listener
    }

    /// Return the listener without closing it.
    pub fn into_listener(self) -> UnixListener {
        self.listener
    }
}
