//! Linux/Unix ncurses adapter. All terminal resources are restored on drop.
use crate::{
    client_session::LiveSession,
    cursor,
    cursor_layout::{self, Viewport},
    engine::{self, Affinity, Document, Edit, Kind},
    keymap::{self, Action, Key, Mode},
    remote_cursors::RemoteCursors,
};
use std::collections::VecDeque;
use std::ffi::{c_char, c_int, c_void};
use std::sync::atomic::{AtomicBool, Ordering};

static INTERRUPTED: AtomicBool = AtomicBool::new(false);

extern "C" fn on_interrupt(_: c_int) {
    INTERRUPTED.store(true, Ordering::Relaxed);
}

#[link(name = "ncursesw")]
extern "C" {
    fn initscr() -> *mut c_void;
    fn endwin() -> c_int;
    fn cbreak() -> c_int;
    fn noecho() -> c_int;
    fn keypad(win: *mut c_void, enabled: bool) -> c_int;
    fn wtimeout(win: *mut c_void, delay: c_int);
    fn wgetch(win: *mut c_void) -> c_int;
    fn getmaxx(win: *const c_void) -> c_int;
    fn getmaxy(win: *const c_void) -> c_int;
    fn werase(win: *mut c_void) -> c_int;
    fn mvwaddnstr(win: *mut c_void, y: c_int, x: c_int, s: *const c_char, n: c_int) -> c_int;
    fn wmove(win: *mut c_void, y: c_int, x: c_int) -> c_int;
    fn wrefresh(win: *mut c_void) -> c_int;
    fn wattron(win: *mut c_void, attrs: c_int) -> c_int;
    fn wattroff(win: *mut c_void, attrs: c_int) -> c_int;
}
extern "C" {
    fn setlocale(category: c_int, locale: *const c_char) -> *mut c_char;
    fn signal(sig: c_int, handler: extern "C" fn(c_int)) -> usize;
}

// Linux ncurses A_REVERSE = NCURSES_BITS(1U, 10), with attribute shift 8.
const A_REVERSE: c_int = 1 << 18;

struct Terminal(*mut c_void);
impl Terminal {
    fn open() -> Result<Self, &'static str> {
        // Linux LC_ALL and SIGINT.
        unsafe {
            if setlocale(6, b"\0".as_ptr().cast()).is_null() {
                return Err("failed to configure locale");
            }
            if signal(2, on_interrupt) == usize::MAX {
                return Err("failed to install SIGINT handler");
            }
            if signal(15, on_interrupt) == usize::MAX {
                return Err("failed to install SIGTERM handler");
            }
            let win = initscr();
            if win.is_null() {
                return Err("failed to initialize terminal");
            }
            let terminal = Self(win);
            if cbreak() == -1 || noecho() == -1 || keypad(win, true) == -1 {
                return Err("failed to configure terminal");
            }
            wtimeout(win, 100);
            Ok(terminal)
        }
    }
    fn put(&self, y: usize, x: usize, text: &str, width: usize) -> Result<(), &'static str> {
        if width == 0 || text.is_empty() {
            return Ok(());
        }
        let bytes = text.as_bytes();
        let count = bytes.len().min(width);
        let rc = unsafe {
            mvwaddnstr(
                self.0,
                y as c_int,
                x as c_int,
                bytes.as_ptr().cast(),
                count as c_int,
            )
        };
        if rc == -1 {
            Err("failed to render terminal")
        } else {
            Ok(())
        }
    }
    fn put_highlighted(&self, y: usize, x: usize, glyph: &str) -> Result<(), &'static str> {
        if unsafe { wattron(self.0, A_REVERSE) } == -1 {
            return Err("failed to enable cursor highlight");
        }
        let result = self.put(y, x, glyph, glyph.len());
        let off = unsafe { wattroff(self.0, A_REVERSE) };
        result?;
        if off == -1 {
            return Err("failed to restore terminal attributes");
        }
        Ok(())
    }
}
impl Drop for Terminal {
    fn drop(&mut self) {
        unsafe {
            endwin();
        }
    }
}

fn decode(code: c_int) -> Key {
    match code {
        27 => Key::Escape,
        10 | 13 | 0o527 => Key::Enter,
        127 | 8 | 0o407 => Key::Backspace,
        0o404 => Key::Left,
        0o405 => Key::Right,
        0o403 => Key::Up,
        0o402 => Key::Down,
        0o632 => Key::Resize,
        0..=255 => Key::Char(code as u8),
        _ => Key::Other,
    }
}

pub fn run() -> Result<bool, &'static str> {
    run_with_session(None)
}

pub fn run_with_session(session: Option<(LiveSession, Document)>) -> Result<bool, &'static str> {
    let (mut live, mut doc) = match session {
        Some((live, doc)) => (Some(live), doc),
        None => (None, Document::new()),
    };
    let term = Terminal::open()?;
    if live.is_some() {
        unsafe {
            wtimeout(term.0, 10);
        }
    }
    let mut mode = Mode::Normal;
    let mut command = String::new();
    let mut status = String::from("Welcome to Clementine!");
    let mut remote_cursors = RemoteCursors::default();
    let mut keys = VecDeque::new();
    let mut cursor_pos = 0;
    let mut top = 0;
    let mut request_id = 1u64;
    while !INTERRUPTED.load(Ordering::Relaxed) {
        if let Some(session) = live.as_mut() {
            session.poll(&mut doc, &mut remote_cursors, &mut cursor_pos, &mut status);
        }
        let text = doc.serialize();
        let (height, width) = unsafe { (getmaxy(term.0), getmaxx(term.0)) };
        if height < 1 || width < 1 {
            return Err("invalid terminal dimensions");
        }
        let (height, width) = (height as usize, width as usize);
        if unsafe { werase(term.0) } == -1 {
            return Err("failed to render terminal");
        }
        if height < 5 || width < 2 {
            term.put(
                0,
                0,
                "Terminal too small. Resize it.",
                width.saturating_sub(1),
            )?;
        } else {
            let (line, _) = crate::text_position::from_offset(text.as_bytes(), cursor_pos, false)
                .map_err(|_| "invalid cursor")?;
            let rows = height - 4;
            if line < top {
                top = line;
            }
            if line - top >= rows {
                top = line - rows + 1;
            }
            if let Some(session) = live.as_ref() {
                let connection = if session.connected {
                    "Connected"
                } else {
                    "DISCONNECTED"
                };
                let peers = remote_cursors.iter().count();
                let header = format!(
                    "Client {} | rev {} | {} | peers {}",
                    session.id, session.revision, connection, peers
                );
                term.put(0, 0, &header, width - 1)?;
            } else {
                term.put(0, 0, "Welcome to Clementine!", width - 1)?;
            }
            let title = match mode {
                Mode::Normal => "-- NORMAL MODE --",
                Mode::Insert => "-- INSERT MODE --",
                Mode::Command => "-- COMMAND MODE --",
            };
            term.put(1, 0, title, width - 1)?;
            let mut lines = text.split('\n').skip(top).peekable();
            for i in 0..rows {
                let Some(raw) = lines.next() else { break };
                let row = cursor_layout::display_row(raw, lines.peek().is_some());
                let mut end = row.len().min(width - 1);
                while !row.is_char_boundary(end) {
                    end -= 1;
                }
                term.put(i + 3, 0, &row[..end], width - 1)?;
            }
            let viewport = Viewport { top, height, width };
            for overlay in cursor_layout::remote_overlays(&text, &remote_cursors, viewport) {
                term.put_highlighted(overlay.screen_row, overlay.column, overlay.glyph)?;
            }
            if mode == Mode::Command {
                term.put(height - 1, 0, ":", 1)?;
                term.put(height - 1, 1, &command, width - 2)?;
            } else {
                let message = if live.is_some() {
                    format!("Length: {} | {}", text.len(), status)
                } else {
                    format!("Length: {} | MOCK - NOT SAVED | {}", text.len(), status)
                };
                term.put(height - 1, 0, &message, width - 1)?;
            }
            // Drawing overlays changes ncurses' position. Restore the local
            // hardware cursor after all document and status drawing.
            if let Some((y, x)) =
                cursor_layout::local_cursor_position(&text, cursor_pos, viewport, mode, &command)
            {
                unsafe {
                    wmove(term.0, y as c_int, x as c_int);
                }
            }
        }
        if unsafe { wrefresh(term.0) } == -1 {
            return Err("failed to render terminal");
        }
        let code = unsafe { wgetch(term.0) };
        if code != -1 {
            keys.push_back(decode(code));
        }
        if height < 5 || width < 2 {
            keys.clear();
            continue;
        }
        let Some(key) = keys.pop_front() else {
            continue;
        };
        let action = keymap::translate(mode, key);
        let is_edit = matches!(
            action,
            Action::Insert(_) | Action::Newline | Action::DeleteBackward
        );
        if is_edit && live.as_ref().is_some_and(|session| session.awaiting_edit()) {
            keys.push_front(key);
            continue;
        }
        match action {
            Action::None | Action::Resize => (),
            Action::InsertMode => {
                mode = Mode::Insert;
                status = "INSERT mode - type text".into();
            }
            Action::CommandMode => {
                mode = Mode::Command;
                command.clear();
            }
            Action::NormalMode => {
                mode = Mode::Normal;
                status = "NORMAL mode".into();
            }
            Action::Left => {
                if cursor_pos > 0
                    && (mode == Mode::Insert || text.as_bytes()[cursor_pos - 1] != b'\n')
                {
                    cursor_pos = cursor::previous(&text, cursor_pos);
                }
            }
            Action::Right => {
                if cursor_pos < text.len()
                    && (mode == Mode::Insert || text.as_bytes()[cursor_pos] != b'\n')
                {
                    cursor_pos = cursor::next(&text, cursor_pos);
                }
            }
            Action::Up | Action::Down => {
                cursor_pos = cursor::vertical(&text, cursor_pos, action == Action::Down)
            }
            Action::Insert(_) | Action::Newline | Action::DeleteBackward => {
                if action == Action::DeleteBackward && cursor_pos == 0 {
                    continue;
                }
                let byte = match action {
                    Action::Insert(c) => c,
                    _ => b'\n',
                };
                let deleting = action == Action::DeleteBackward;
                let op = Edit {
                    kind: if deleting { Kind::Delete } else { Kind::Insert },
                    start: if deleting {
                        cursor::previous(&text, cursor_pos)
                    } else {
                        cursor_pos
                    },
                    end: cursor_pos,
                    payload: if deleting {
                        &[]
                    } else {
                        std::slice::from_ref(&byte)
                    },
                    client_id: 1,
                    request_id,
                    base_revision: doc.revision(),
                };
                if let Some(session) = live.as_mut() {
                    if !session.can_edit() {
                        status = session.blocked_status().into();
                        continue;
                    }
                    let operation = crate::protocol::Operation {
                        kind: op.kind,
                        start: op.start as u64,
                        end: op.end as u64,
                        text: String::from_utf8_lossy(op.payload).into_owned(),
                    };
                    match session.edit(operation) {
                        Ok(()) => status = "Edit pending".into(),
                        Err(error) => status = format!("Cannot send edit: {error:?}"),
                    }
                    continue;
                }
                match engine::map_cursor(&op, text.len(), cursor_pos, Affinity::Right)
                    .and_then(|mapped| doc.apply(&op).map(|_| mapped))
                {
                    Ok(mapped) => {
                        cursor_pos = mapped;
                        request_id = request_id.wrapping_add(1);
                        status = "Document updated".into();
                    }
                    Err(e) => status = format!("Error: {e:?}"),
                }
            }
            Action::Append(c) => {
                if command.len() < 63 {
                    command.push(c as char);
                }
            }
            Action::CommandBackspace => {
                command.pop();
            }
            Action::Cancel => {
                command.clear();
                mode = Mode::Normal;
            }
            Action::Submit => {
                if command == "q" || command == "q!" {
                    return Ok(false);
                }
                if !command.is_empty() {
                    status = "Error: Unknown command".into();
                }
                command.clear();
                mode = Mode::Normal;
            }
        }
    }
    Ok(true)
}
