// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union Word { u8 bytes[8]; u16 halves[4]; u32 words[2]; u64 whole; };

// Only fields use the address of the local.
[[noinline, runtime_only]] global u32 gather(const u8 *p, u32 step) {
    stack volatile union Word word;
    word.bytes[0] = p[0];
    word.bytes[1] = p[step];
    word.bytes[2] = p[step * 2];
    word.bytes[3] = p[step * 3];
    word.halves[2] = 0x1234;
    word.halves[3] = word.halves[0];
    return word.words[0] + word.words[1];
}

// A subscript needs the address in a register, and the fields use it too.
[[noinline, runtime_only]] global u32 pick(const u8 *p, u32 which) {
    stack volatile union Word word;
    word.words[0] = p[0];
    word.words[1] = p[1];
    word.bytes[which & 7] = p[2];
    word.bytes[(which + 3) & 7] = p[3];
    return word.words[0] + word.words[1];
}

// Some fields lie beyond the reach of half words and pairs on ARM.
[[noinline, runtime_only]] global u64 distant(u32 a, u64 b) {
    stack volatile u32 rows[70];
    stack volatile union Word word;
    rows[0] = a;
    rows[69] = a + 1;
    word.whole = b;
    word.halves[1] = (u16)a;
    return word.whole + rows[0] + rows[69];
}

global i32 test_main() {
    const u8 bytes[4] = {1, 2, 3, 4};
    union Word expected;
    expected.bytes[0] = 1;
    expected.bytes[1] = 2;
    expected.bytes[2] = 3;
    expected.bytes[3] = 4;
    expected.halves[2] = 0x1234;
    expected.halves[3] = expected.halves[0];
    if (gather(bytes, 1) != expected.words[0] + expected.words[1]) return 1;
    for (u32 which = 0; which < 8; which++) {
        expected.words[0] = 1;
        expected.words[1] = 2;
        expected.bytes[which] = 3;
        expected.bytes[(which + 3) & 7] = 4;
        if (pick(bytes, which) != expected.words[0] + expected.words[1]) return 2;
    }
    expected.whole = 0x123456789abcdef0;
    expected.halves[1] = 77;
    if (distant(77, 0x123456789abcdef0) != expected.whole + 77 + 78) return 3;
    return 0;
}

global i32 test_entry() { return test_main(); }
