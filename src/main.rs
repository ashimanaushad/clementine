use clementine::engine::Document;
use clementine::session::SessionServer;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};

const DEFAULT_SOCKET: &str = "/tmp/clementine.sock";
static STOP: AtomicBool = AtomicBool::new(false);

extern "C" fn request_stop(_: i32) {
    STOP.store(true, Ordering::Relaxed);
}

#[cfg(unix)]
fn install_stop_signals() -> Result<(), std::io::Error> {
    use std::os::raw::c_int;
    type SignalHandler = usize;
    extern "C" {
        fn signal(signal: c_int, handler: SignalHandler) -> SignalHandler;
    }
    for signal_number in [2, 15] {
        // SAFETY: `request_stop` has the C signal-handler ABI and only stores
        // to a process-wide atomic. The returned value is SIG_ERR on failure.
        let handler = request_stop as *const () as SignalHandler;
        if unsafe { signal(signal_number, handler) } == usize::MAX {
            return Err(std::io::Error::last_os_error());
        }
    }
    Ok(())
}

fn serve(path: PathBuf) -> Result<(), clementine::session::SessionIoError> {
    install_stop_signals()?;
    let mut server = SessionServer::bind(&path, Document::new())?;
    eprintln!("clementine: session listening on {}", path.display());
    server.run_until(&STOP)?;
    Ok(())
}

fn main() {
    let mut args = std::env::args_os().skip(1);
    let command = args.next();
    let code = match command.as_deref() {
        Some(value) if value == "--serve" || value == "--new" => {
            let path = args
                .next()
                .map(PathBuf::from)
                .unwrap_or_else(|| DEFAULT_SOCKET.into());
            if args.next().is_some() {
                eprintln!("usage: clementine --serve [SOCKET_PATH]");
                2
            } else if let Err(error) = serve(path) {
                eprintln!("clementine: session error: {error:?}");
                1
            } else {
                0
            }
        }
        Some(value) if value == "--help" || value == "-h" => {
            println!("Usage: clementine [--serve [SOCKET_PATH] | --new [SOCKET_PATH]]\n       clementine (no arguments) starts the local editor");
            0
        }
        Some(_) => {
            eprintln!("usage: clementine [--serve [SOCKET_PATH] | --new [SOCKET_PATH]]");
            2
        }
        None => match clementine::ui::run() {
            Ok(true) => 130,
            Ok(false) => 0,
            Err(error) => {
                eprintln!("clementine: error: {error}");
                1
            }
        },
    };
    std::process::exit(code);
}
