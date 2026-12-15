// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define TEST [[noinline, runtime_only]] global

TEST u8 octet(u8 x) { return (u8)(x + 25 - 6); }
TEST i8 signed_octet(i8 x) { return (i8)(x - 21 + 4); }
TEST u16 half(u16 x) { return (u16)(x - 45 - 5); }
TEST i16 signed_half(i16 x) { return (i16)(x + 32 + 7); }
TEST u32 word(u32 x) { return 11u32 + (x - 3u32) + 9u32; }
TEST i32 signed_word(i32 x) { return (x + 27 - 5) >> 1; }
TEST u64 pair(u64 x) { return x - 41u64 - 17u64; }
TEST i64 signed_pair(i64 x) { return x - 93i64 + 31i64; }
TEST u128 wide(u128 x) { return x + 0x10000000000000007u128 - 0xffffffffffffffffu128; }
TEST i128 signed_wide(i128 x) { return x - 7i128 + 20i128; }
TEST u32 cancel(u32 x) { return x + 122u32 - 122u32; }
TEST i32 large(i32 x) { return (x + 2147483647 + 2) > 0; }
TEST i32 mixed(u32 x) { return ((i32)(x + 15u32) - 8) > 0; }

TEST u32 local(u32 x) {
    const u32 n = x - 80u32;
    return n + 56u32;
}

TEST u32 shared(u32 x, u32 *saved) {
    u32 n = x + 6u32;
    *saved = n;
    return n + 7u32;
}

#define SHARED(NAME, AMOUNT) \
    TEST uptr NAME(uptr x, uptr *saved) { \
        uptr n = x + (uptr)(AMOUNT); \
        *saved = n; \
        return n + 2u32; \
    }

SHARED(beyond_short, 32766)
SHARED(beyond_page, 4095)
SHARED(beyond_word, 2147483647)

global volatile u32 seen;
TEST void publish(u32 value) { seen = value; }

TEST u32 across_call(u32 x) {
    u32 n = x + 6u32;
    publish(n);
    seen = n;
    return n + 7u32;
}

// A last read as an argument still ends before the call clobbers.
TEST u32 call_argument(u32 x) {
    u32 n = x + 6u32;
    seen = n;
    publish(x);
    seen = n;
    return n + 7u32;
}

TEST u32 already_live(u32 x) {
    u32 n = x + 6u32;
    publish(n);
    seen = n;
    u32 result = n + 7u32;
    seen = x;
    return result;
}

// Keep enough independent reads live to exhaust the volatile registers.
TEST u32 crowded(u32 x) {
    u32 n = x + 6u32;
    u32 a = seen, b = seen, c = seen, d = seen, e = seen;
    u32 f = seen, g = seen, h = seen, i = seen, j = seen;
    u32 k = seen, l = seen, m = seen, p = seen, q = seen;
    u32 r = seen, s = seen, t = seen;
    seen = n;
    u32 result = n + 7u32;
    seen = a + b + c + d + e + f + g + h + i + j + k + l + m + p + q + r + s + t;
    return result;
}

TEST u32 *advance(u32 *p) {
    u32 *const next = p + 9;
    return next - 5;
}

TEST u32 *two_pointers(u32 *p, u32 **saved) {
    u32 *n = p + 3;
    *saved = n;
    return n + 4;
}

TEST u8 *different_units(u32 *p) { return (u8 *)(p + 3) + 2; }
TEST u32 narrow(u32 x) { return (u32)(u8)(x + 1u32) + 2u32; }

TEST u32 consume(u32 *p) { return p[0] + p[1] + p[7]; }

// The initialization can use the allocated register directly even
// while the offset is still expressed in virtual registers.
TEST u32 live_address(u32 value) {
    u32 words[16] = {0};
    words[9] = value;
    return consume(words + 8);
}

TEST u32 read_back(uptr address, uptr delta) {
    return *(u8 *)(address - delta);
}

#define FRAME(NAME, DELTA) \
    TEST u32 NAME() { \
        u8 bytes[32]; \
        bytes[0] = 73; \
        return read_back((uptr)bytes + (uptr)(DELTA), (uptr)(DELTA)); \
    }

FRAME(frame_small, 13)
FRAME(frame_low, -19)
FRAME(frame_page, 4096)
FRAME(frame_last, 4095)
FRAME(frame_past, 4097)
FRAME(frame_shift, 0xfff000)
FRAME(frame_far, 0x1000000)
FRAME(frame_short, 32751)
FRAME(frame_long, 32752)
FRAME(frame_max, 2147483647)
FRAME(frame_over, 2147483648u32)

global i32 test_entry() {
    u32 a[16];
    if (octet(250) != 13 || signed_octet(10) != -7) return 1;
    if (half(21) != 65507 || signed_half(-100) != -61) return 2;
    if (word(0xfffffff0u32) != 1u32 || signed_word(-29) != -4) return 3;
    if (pair(55u64) != 0xfffffffffffffffdu64 || signed_pair(-20) != -82) return 4;
    if (wide(0xffffffffffffffffu128) != 0x10000000000000007u128 ||
        signed_wide(-12) != 1) return 5;
    if (cancel(75) != 75 || local(43) != 19) return 6;
    if (large(-2) != 1 || large(-2147483647) != 1 ||
        mixed(0xfffffffeu32) != 1 || mixed(0x7fffffffu32) != 0) return 7;
    if (shared(7, a) != 20 || a[0] != 13) return 8;
    if (advance(a) != a + 4 || different_units(a) != (u8 *)a + 14) return 9;
    if (narrow(255) != 2) return 10;
    if (frame_small() != 73 || frame_low() != 73 || frame_page() != 73 ||
        frame_last() != 73 || frame_past() != 73 || frame_shift() != 73 ||
        frame_far() != 73 || frame_short() != 73 || frame_long() != 73 ||
        frame_max() != 73 || frame_over() != 73) return 11;
    uptr saved;
    if (beyond_short(2, &saved) != 32770u32 || saved != 32768u32) return 12;
    if (beyond_page(1, &saved) != 4098u32 || saved != 4096u32) return 13;
    if (beyond_word(0, &saved) != 2147483649u32 || saved != 2147483647u32) return 14;
    u32 *q;
    if (two_pointers(a, &q) != a + 7 || q != a + 3) return 15;
    if (live_address(23) != 23) return 16;
    if (across_call(7) != 20 || seen != 13) return 17;
    if (already_live(7) != 20 || seen != 7) return 18;
    seen = 3;
    if (crowded(7) != 20 || seen != 54) return 19;
    if (call_argument(7) != 20 || seen != 13) return 20;
    return 0;
}

global i32 test_main() { return test_entry(); }
