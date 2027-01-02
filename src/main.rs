use clementine::{client_session::LiveSession, ui};

fn main() {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    let session = match args.as_slice() {
        [] => Ok(None),
        [flag, path] if flag == "--new" && !path.is_empty() => LiveSession::host(path).map(Some),
        [flag, path] if flag == "--join" && !path.is_empty() => LiveSession::join(path).map(Some),
        _ => {
            eprintln!("Usage: clementine [--new SOCKET_PATH | --join SOCKET_PATH]");
            std::process::exit(1);
        }
    };
    let code = match session {
        Ok(session) => match ui::run_with_session(session) {
            Ok(true) => 130,
            Ok(false) => 0,
            Err(error) => {
                eprintln!("clementine: error: {error}");
                1
            }
        },
        Err(error) => {
            eprintln!("clementine: {error}");
            1
        }
    };
    std::process::exit(code);
}
