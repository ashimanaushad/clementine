use clementine::rope::{Rope, RopeError};

#[test]
fn utf8_ranges_and_atomic_errors() {
    let mut r = Rope::from_bytes("aé\r\n中".as_bytes()).unwrap();
    assert_eq!(r.len(), 8);
    assert_eq!(r.extract(1, 3).unwrap(), "é");
    assert_eq!(r.delete(2, 3), Err(RopeError::Utf8));
    assert_eq!(r.replace(0, 1, &[0xff]), Err(RopeError::Utf8));
    assert_eq!(r.insert(0, b"x\0y"), Err(RopeError::Nul));
    assert_eq!(r.extract(9, 9), Err(RopeError::Range));
    assert_eq!(r.extract(0, r.len()).unwrap(), "aé\r\n中");
    r.delete(0, r.len()).unwrap();
    assert!(r.is_empty());
    assert_eq!(r.extract(0, 0).unwrap(), "");
}

#[test]
fn malformed_utf8_is_rejected() {
    for bytes in [
        &[0xc0, 0x80][..],
        &[0xed, 0xa0, 0x80],
        &[0xf4, 0x90, 0x80, 0x80],
        &[0xe2, 0x82],
        &[0x80],
    ] {
        assert!(matches!(Rope::from_bytes(bytes), Err(RopeError::Utf8)));
    }
}

#[test]
fn edits_match_string_reference_across_many_leaves() {
    let mut expected = "abcé中\n".repeat(400);
    let mut rope = Rope::from_bytes(expected.as_bytes()).unwrap();
    let mut seed = 17u64;
    for i in 0..4000 {
        seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1);
        let boundaries: Vec<_> = expected
            .char_indices()
            .map(|(i, _)| i)
            .chain(std::iter::once(expected.len()))
            .collect();
        let a = seed as usize % boundaries.len();
        let b = (a + (seed >> 32) as usize % 5).min(boundaries.len() - 1);
        let (start, end) = (boundaries[a], boundaries[b]);
        let insert = ["", "x", "é", "\n", "中ab"][i % 5];
        rope.replace(start, end, insert.as_bytes()).unwrap();
        expected.replace_range(start..end, insert);
        assert_eq!(rope.len(), expected.len());
        assert_eq!(rope.extract(0, rope.len()).unwrap(), expected);
    }
}

#[test]
fn repeated_end_edits() {
    let mut rope = Rope::new();
    for _ in 0..5000 {
        rope.insert(rope.len(), b"x").unwrap();
    }
    assert_eq!(rope.extract(0, rope.len()).unwrap(), "x".repeat(5000));
    for _ in 0..5000 {
        rope.delete(0, 1).unwrap();
    }
    assert!(rope.is_empty());
}
