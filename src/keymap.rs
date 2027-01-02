//! Terminal-independent modal input translation.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Mode {
    Normal,
    Insert,
    Command,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Key {
    Char(u8),
    Escape,
    Enter,
    Backspace,
    Left,
    Right,
    Up,
    Down,
    Resize,
    Other,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Action {
    None,
    InsertMode,
    CommandMode,
    NormalMode,
    Left,
    Right,
    Up,
    Down,
    Insert(u8),
    Newline,
    DeleteBackward,
    Append(u8),
    CommandBackspace,
    Submit,
    Cancel,
    Resize,
}

pub fn translate(mode: Mode, key: Key) -> Action {
    use Action as A;
    use Key as K;
    if key == K::Resize {
        return A::Resize;
    }
    match (mode, key) {
        (Mode::Normal, K::Char(b'i')) => A::InsertMode,
        (Mode::Normal, K::Char(b':')) => A::CommandMode,
        (Mode::Normal, K::Char(b'h')) | (Mode::Normal | Mode::Insert, K::Left) => A::Left,
        (Mode::Normal, K::Char(b'l')) | (Mode::Normal | Mode::Insert, K::Right) => A::Right,
        (Mode::Normal, K::Char(b'k')) | (Mode::Normal | Mode::Insert, K::Up) => A::Up,
        (Mode::Normal, K::Char(b'j')) | (Mode::Normal | Mode::Insert, K::Down) => A::Down,
        (Mode::Insert, K::Char(c @ 32..=126)) => A::Insert(c),
        (Mode::Insert, K::Escape) => A::NormalMode,
        (Mode::Insert, K::Enter) => A::Newline,
        (Mode::Insert, K::Backspace) => A::DeleteBackward,
        (Mode::Command, K::Char(c @ 32..=126)) => A::Append(c),
        (Mode::Command, K::Backspace) => A::CommandBackspace,
        (Mode::Command, K::Enter) => A::Submit,
        (Mode::Command, K::Escape) => A::Cancel,
        _ => A::None,
    }
}
