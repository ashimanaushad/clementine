use clementine::socket::SocketGuard;
use std::fs;
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};

static NEXT_ID: AtomicUsize = AtomicUsize::new(0);

struct TestDirectory(PathBuf);

impl TestDirectory {
    fn new() -> Self {
        loop {
            let path = std::env::temp_dir().join(format!(
                "clementine-listener-test-{}-{}",
                std::process::id(),
                NEXT_ID.fetch_add(1, Ordering::Relaxed)
            ));
            match fs::create_dir(&path) {
                Ok(()) => return Self(path),
                Err(error) if error.kind() == std::io::ErrorKind::AlreadyExists => continue,
                Err(error) => panic!("create test directory: {error}"),
            }
        }
    }
}

impl Drop for TestDirectory {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

#[test]
fn guard_exposes_listener_and_can_return_ownership() {
    let directory = TestDirectory::new();
    let path = directory.0.join("session.sock");
    let guard = SocketGuard::new(UnixListener::bind(&path).unwrap());
    let client = UnixStream::connect(&path).unwrap();
    let (_server, _) = guard.listener().accept().unwrap();
    drop(client);

    let listener = guard.into_listener();
    let _client = UnixStream::connect(&path).unwrap();
    let (_server, _) = listener.accept().unwrap();
}

#[test]
fn dropping_guard_closes_listener() {
    let directory = TestDirectory::new();
    let path = directory.0.join("session.sock");
    let guard = SocketGuard::new(UnixListener::bind(&path).unwrap());
    drop(guard);
    assert!(UnixStream::connect(&path).is_err());
}
