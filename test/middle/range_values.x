// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Two tests of one integer whose result is a value: a range, its complement,
// or two integers that differ in one bit take one test. test_main returns
// zero when every function agrees with the same tests on an opaque copy.

[[noinline]] global i32 letter(i32 c) { return c >= 'a' && c <= 'z'; }
[[noinline]] global i32 early_letter(u8 c) {
    if (c < 'a' || c > 'z') return 0;
    return 1;
}
[[noinline]] global i32 not_letter(u32 c) { return !(c >= 97u32 && c <= 122u32); }
[[noinline]] global bool outside(i32 c) { return c < 10 || c > 20; }
[[noinline]] global i32 adjacent(i32 c) { return c == 3 || c == 4; }
[[noinline]] global i32 signed_range(i32 c) { return c > -20 && c < 20; }
[[noinline]] global i32 long_range(i64 c) { return c >= 97 && c <= 122; }
[[noinline]] global i32 nested(i32 c, i32 *p) {
    i32 r = 0;
    if (c >= 5) {
        if (c < 9) r = 1;
    }
    *p = r;
    return r + c;
}
[[noinline]] global i32 chosen(i32 c) { return c >= 5 ? (i32)(c < 9) : 0; }
[[noinline]] global i32 either_case(i32 c) { return c == 'e' || c == 'E'; }
[[noinline]] global i32 neither_case(i32 c) { return c != 'e' && c != 'E'; }
[[noinline]] global i32 count_either(const u8 *text) {
    i32 count = 0;
    for (; *text != 0; ++text) {
        if (*text == 'e' || *text == 'E') ++count;
    }
    return count;
}
// Not one test: a gap, two bits, another integer, and a zero.
[[noinline]] global i32 gap(i32 c) { return c == 3 || c == 9; }
[[noinline]] global i32 two_integers(i32 c, i32 d) { return c >= 5 && d < 9; }
[[noinline]] global i32 zero_or_bit(i32 c) { return c == 0 || c == 8; }
[[noinline]] global i32 all(i32 c) { return c >= 5 || c < 9; }
[[noinline]] global i32 none(i32 c) { return c >= 9 && c < 5; }
// Every case of a longer list.
[[noinline]] global i32 listed(i32 c) {
    return c == 1 || c == 18 || c == 25 || c == 33 || c == 39 || c == 47 || c == 55 || c == 64 || c == 74;
}

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

[[noinline]] static void check(i32 c) {
    volatile i32 opaque = c;
    const i32 low = opaque >= 5 ? 1 : 0;
    const i32 small = opaque < 'a' ? 0 : opaque > 'z' ? 0 : 1;
    expect(letter(c) == small && long_range((i64)c) == small);
    expect(long_range((i64)c + 0x100000000i64) == 0);
    const i32 byte = opaque & 255;
    expect(early_letter((u8)c) == (byte < 'a' ? 0 : byte > 'z' ? 0 : 1));
    expect(not_letter((u32)c) == 1 - small);
    expect((i32)outside(c) == (opaque < 10 ? 1 : opaque > 20 ? 1 : 0));
    expect(adjacent(c) == (opaque == 3 ? 1 : opaque == 4 ? 1 : 0));
    expect(signed_range(c) == (opaque <= -20 ? 0 : opaque >= 20 ? 0 : 1));
    i32 stored = 7;
    const i32 inside = low == 0 ? 0 : opaque < 9 ? 1 : 0;
    expect((u32)nested(c, &stored) == (u32)opaque + (u32)inside && stored == inside && chosen(c) == inside);
    const i32 e = opaque == 101 ? 1 : opaque == 69 ? 1 : 0;
    expect(either_case(c) == e && neither_case(c) == 1 - e);
    const u8 text[4] = {(u8)(c | 1), 'E', (u8)(c | 1), 0};
    const i32 odd = byte | 1;
    expect(count_either(text) == 1 + (odd == 101 ? 2 : odd == 69 ? 2 : 0));
    expect(gap(c) == (opaque == 3 ? 1 : opaque == 9 ? 1 : 0));
    expect(two_integers(c, 8) == low && two_integers(c, 9) == 0);
    expect(zero_or_bit(c) == (opaque == 0 ? 1 : opaque == 8 ? 1 : 0) && all(c) == 1 && none(c) == 0);
    const i32 cases[9] = {1, 18, 25, 33, 39, 47, 55, 64, 74};
    i32 found = 0;
    for (i32 i = 0; i < 9; ++i) {
        if (cases[i] == opaque) found = 1;
    }
    expect(listed(c) == found);
}

global u32 test_main() {
    for (i32 c = -300; c < 300; ++c) check(c);
    check(2147483647);
    check(-2147483647 - 1);
    check(-2147483647);
    return failures;
}

global u32 test_entry() { return test_main(); }
