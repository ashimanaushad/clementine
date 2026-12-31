//! Persistent AVL rope. All offsets are UTF-8 byte offsets.
use std::sync::Arc;

const LEAF_MAX: usize = 256;
pub const MAX_BYTES: usize = isize::MAX as usize - 1;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RopeError {
    Range,
    Utf8,
    Nul,
    Limit,
}

type Link = Option<Arc<Node>>;

#[derive(Debug)]
struct Node {
    len: usize,
    height: u32,
    kind: Kind,
}

#[derive(Debug)]
enum Kind {
    Leaf(String),
    Branch(Arc<Node>, Arc<Node>),
}

fn leaf(s: &str) -> Link {
    if s.is_empty() {
        return None;
    }
    Some(Arc::new(Node {
        len: s.len(),
        height: 1,
        kind: Kind::Leaf(s.to_owned()),
    }))
}

fn branch(l: Arc<Node>, r: Arc<Node>) -> Arc<Node> {
    Arc::new(Node {
        len: l.len + r.len,
        height: 1 + l.height.max(r.height),
        kind: Kind::Branch(l, r),
    })
}

fn children(n: &Arc<Node>) -> (Arc<Node>, Arc<Node>) {
    match &n.kind {
        Kind::Branch(l, r) => (l.clone(), r.clone()),
        Kind::Leaf(_) => unreachable!("a leaf cannot be unbalanced"),
    }
}

fn balance(l: Arc<Node>, r: Arc<Node>) -> Arc<Node> {
    if l.height > r.height + 1 {
        let (ll, lr) = children(&l);
        if ll.height >= lr.height {
            branch(ll, branch(lr, r))
        } else {
            let (lrl, lrr) = children(&lr);
            branch(branch(ll, lrl), branch(lrr, r))
        }
    } else if r.height > l.height + 1 {
        let (rl, rr) = children(&r);
        if rr.height >= rl.height {
            branch(branch(l, rl), rr)
        } else {
            let (rll, rlr) = children(&rl);
            branch(branch(l, rll), branch(rlr, rr))
        }
    } else {
        branch(l, r)
    }
}

fn join(l: Link, r: Link) -> Link {
    match (l, r) {
        (None, x) | (x, None) => x,
        (Some(l), Some(r)) => {
            if l.height > r.height + 1 {
                let (ll, lr) = children(&l);
                Some(balance(ll, join(Some(lr), Some(r)).unwrap()))
            } else if r.height > l.height + 1 {
                let (rl, rr) = children(&r);
                Some(balance(join(Some(l), Some(rl)).unwrap(), rr))
            } else {
                Some(branch(l, r))
            }
        }
    }
}

fn split(root: Link, at: usize) -> (Link, Link) {
    let Some(n) = root else { return (None, None) };
    if at == 0 {
        return (None, Some(n));
    }
    if at == n.len {
        return (Some(n), None);
    }
    match &n.kind {
        Kind::Leaf(s) => (leaf(&s[..at]), leaf(&s[at..])),
        Kind::Branch(l, r) if at < l.len => {
            let (a, b) = split(Some(l.clone()), at);
            (a, join(b, Some(r.clone())))
        }
        Kind::Branch(l, r) => {
            let (a, b) = split(Some(r.clone()), at - l.len);
            (join(Some(l.clone()), a), b)
        }
    }
}

fn build(s: &str) -> Link {
    if s.len() <= LEAF_MAX {
        return leaf(s);
    }
    let mut mid = s.len() / 2;
    while !s.is_char_boundary(mid) {
        mid += 1;
    }
    join(build(&s[..mid]), build(&s[mid..]))
}

fn append_range(n: &Node, start: usize, end: usize, out: &mut String) {
    if start == end {
        return;
    }
    match &n.kind {
        Kind::Leaf(s) => out.push_str(&s[start..end]),
        Kind::Branch(l, r) => {
            if start < l.len {
                append_range(l, start, end.min(l.len), out);
            }
            if end > l.len {
                append_range(r, start.saturating_sub(l.len), end - l.len, out);
            }
        }
    }
}

fn boundary(n: &Node, at: usize) -> bool {
    if at == n.len {
        return true;
    }
    match &n.kind {
        Kind::Leaf(s) => s.is_char_boundary(at),
        Kind::Branch(l, _) if at < l.len => boundary(l, at),
        Kind::Branch(l, r) => boundary(r, at - l.len),
    }
}

fn validate(bytes: &[u8]) -> Result<&str, RopeError> {
    if bytes.contains(&0) {
        return Err(RopeError::Nul);
    }
    std::str::from_utf8(bytes).map_err(|_| RopeError::Utf8)
}

#[derive(Debug, Default)]
pub struct Rope {
    root: Link,
}

impl Rope {
    pub fn new() -> Self {
        Self::default()
    }
    pub fn from_bytes(bytes: &[u8]) -> Result<Self, RopeError> {
        if bytes.len() > MAX_BYTES {
            return Err(RopeError::Limit);
        }
        Ok(Self {
            root: build(validate(bytes)?),
        })
    }
    pub fn len(&self) -> usize {
        self.root.as_ref().map_or(0, |n| n.len)
    }
    pub fn is_empty(&self) -> bool {
        self.root.is_none()
    }
    pub fn check_range(&self, start: usize, end: usize) -> Result<(), RopeError> {
        if start > end || end > self.len() {
            return Err(RopeError::Range);
        }
        if let Some(n) = &self.root {
            if !boundary(n, start) || !boundary(n, end) {
                return Err(RopeError::Utf8);
            }
        }
        Ok(())
    }
    pub fn extract(&self, start: usize, end: usize) -> Result<String, RopeError> {
        self.check_range(start, end)?;
        let mut out = String::with_capacity(end - start);
        if let Some(n) = &self.root {
            append_range(n, start, end, &mut out);
        }
        Ok(out)
    }
    pub fn insert(&mut self, pos: usize, bytes: &[u8]) -> Result<(), RopeError> {
        self.replace(pos, pos, bytes)
    }
    pub fn delete(&mut self, start: usize, end: usize) -> Result<(), RopeError> {
        self.replace(start, end, &[])
    }
    pub fn replace(&mut self, start: usize, end: usize, bytes: &[u8]) -> Result<(), RopeError> {
        self.check_range(start, end)?;
        let retained = self.len() - (end - start);
        if bytes.len() > MAX_BYTES - retained {
            return Err(RopeError::Limit);
        }
        let text = validate(bytes)?;
        let (before, rest) = split(self.root.clone(), start);
        let (_, after) = split(rest, end - start);
        self.root = join(join(before, build(text)), after);
        Ok(())
    }
}
