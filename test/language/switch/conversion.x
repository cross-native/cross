// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 squares(in i8 x) {
    switch (x) {
    case -4: return 16;
    case -3: return 9;
    case -2: return 4;
    case -1: return 1;
    case 0: return 0;
    case 1: return 1;
    case 3: return 9;
    case 4: return 16;
    default: return 19;
    }
}

[[noinline]] global u32 columns(in u16 x, in u32 y) {
    u32 a, b;
    switch (x) {
    case 65000: a = 400; b = 0; break;
    case 65001: a = 397; b = 1; break;
    case 65002: a = 394; b = 4; break;
    case 65003: a = 391; b = 9; break;
    case 65004: a = 388; b = 16; break;
    case 65005: a = 385; b = 25; break;
    case 65006: a = 382; b = 36; break;
    case 65007: a = 379; b = 49; break;
    case 65008: a = 376; b = 64; break;
    case 65009: a = 373; b = 81; break;
    default: a = y; b = 9; break;
    }
    return a ^ (b + y);
}

// One modular interval straddles the sign bit of the selector.
// The result wraps independently at sixteen bits.
[[noinline]] global u16 affine(in u32 x) {
    switch (x) {
    case 0x7ffffffcu32: return 65533;
    case 0x7ffffffdu32: return 65534;
    case 0x7ffffffeu32: return 65535;
    case 0x7fffffffu32: return 0;
    case 0x80000000u32: return 1;
    case 0x80000001u32: return 2;
    case 0x80000002u32: return 3;
    case 0x80000003u32: return 4;
    default: return 100;
    }
}

static volatile u32 visits;
[[noinline]] global u64 effects(in u64 x, in u64 other) {
    switch (x) {
    case 0xfffffffffffffffbu64: return 125;
    case 0xfffffffffffffffcu64: return 64;
    case 0xfffffffffffffffdu64: return 27;
    case 0xfffffffffffffffeu64: return 8;
    case 0xffffffffffffffffu64: return 1;
    case 0: return 0;
    case 1: return 1;
    case 2: return 8;
    case 4: return 64;
    case 5: return 125;
    default: ++visits; return other;
    }
}

[[noinline]] global bool member(in u8 x) {
    switch (x) {
    case 0: case 1: case 4: case 9: case 16: case 25: case 36: case 49: case 63:
        return (bool)1;
    default: return (bool)0;
    }
}

[[noinline]] global i32 shared(in i32 x, in i32 y) {
    switch (x) {
    case -8: case -7: case -6: case -5: case -4: case -3: case -2: case -1:
    case 23:
        return y + x;
    case 0: case 2: case 4: case 6: case 8: case 10: case 12: case 14:
        return y - x;
    default: return y * 2;
    }
}

[[noinline]] global i32 distinct(in i64 x, in i32 y) {
    switch (x) {
    case -4: case -2: case 0: case 2: case 4: case 6:
    case 49: case 51: case 53: case 55: case 57: case 59:
        return y + 1;
    default: return y - 1;
    }
}

// Only low bits set in the first mask, but the checked index can
// reach 63. A 32-bit shift would alias the two halves of this set.
[[noinline]] global i32 halves(in u8 x, in i32 y) {
    switch (x) {
    case 0: case 2: case 4: case 6: case 8: case 10: case 12: case 14:
    case 16: case 18: case 20: case 22: case 24: case 26: case 28: case 30:
        return y + 1;
    case 33: case 37: case 41: case 45: case 49: case 53: case 57: case 63:
        return y - 1;
    default: return y;
    }
}

[[noinline]] global u64 high(in u64 x) {
    switch (x) {
    case 0x8000000000000000u64: return 0x0102030405060708u64;
    case 0x8000000000000001u64: return 0x23456789abcdef01u64;
    case 0x8000000000000002u64: return 0x123456789abcdef0u64;
    case 0x8000000000000003u64: return 0x1122334455667788u64;
    case 0x8000000000000004u64: return 0xff00336699663300u64;
    case 0x8000000000000005u64: return 0x0100000000abcdefu64;
    case 0x8000000000000006u64: return 0x0102030405060709u64;
    case 0x8000000000000007u64: return 0x23456789abcdef02u64;
    default: return x;
    }
}

// Normalize a tag then select a nonconstant operation.
static i32 normalize(in i32 x) {
    i32 r = 0;
    switch (x) {
    case 0: break;
    case 1: r = 1; break;
    case 2: r = 2; break;
    }
    return r;
}

[[noinline]] global i32 cascade(in i32 x, in i32 a, in i32 b) {
    switch (normalize(x)) {
    case 0: return a+b;
    case 1: return a-b;
    case 2: return a+b;
    default: return b;
    }
}

// Bytes and halfwords in equal steps, which wrap in the last function.
[[noinline]] global u8 steps_up(u32 x) {
    u8 result = 1;
    switch (x) {
    case 3: result = 1; break;
    case 4: result = 9; break;
    case 5: result = 17; break;
    case 6: result = 25; break;
    case 7: result = 33; break;
    case 8: result = 41; break;
    }
    return result;
}

[[noinline]] global i16 steps_down(u32 x) {
    switch (x) {
    case 0: return 300;
    case 1: return 265;
    case 2: return 230;
    case 3: return 195;
    case 4: return 160;
    case 5: return 125;
    default: return 0;
    }
}

[[noinline]] global u8 steps_around(u32 x) {
    switch (x) {
    case 10: return 5;
    case 11: return 82;
    case 12: return 159;
    case 13: return 236;
    case 14: return 57;
    case 15: return 134;
    default: return 3;
    }
}

global i32 test_entry() {
    visits = 0;
    u32 expected = 0;
    for (i32 i = -128; i <= 127; ++i) {
        if (cascade(i, 20, 3) != (i == 1 ? 17 : 23)) return 13;
        const u32 step = (u32)i;
        if (steps_up(step) != (step >= 3 && step <= 8 ? 8 * step - 23 : 1)) return 14;
        if (steps_down(step) != (step <= 5 ? 300 - 35 * i : 0)) return 15;
        if (steps_around(step) != (step >= 10 && step <= 15 ? (u8)(5 + 77 * (step - 10)) : 3)) return 16;
        if (squares((i8)i) != (i >= -4 && i <= 4 && i != 2 ? i * i : 19)) return 1;
        const u32 j = (u32)i;
        const u32 y = j + 138;
        if (affine(j + 0x80000000u32) != (i >= -4 && i < 4 ? (u16)(i + 1) : 100))
            return 12;
        const u32 a = j < 10 ? 400 - 3 * j : y;
        const u32 b = j < 10 ? j * j : 9;
        if (columns((u16)(i + 65000), y) != (a ^ (b + y))) return 2;
        const i32 k = i < 0 ? -i : i;
        const bool hit = k <= 5 && i != 3;
        if (!hit) ++expected;
        if (effects((u64)i, (u64)y) != (hit ? (u64)(k * k * k) : (u64)y)) return 3;
        if (visits != expected) return 4;
        bool want = i == 63;
        for (i32 n = 0; n < 8; ++n) if (n * n == i) want = (bool)1;
        if (member((u8)i) != want) return 5;
        const bool first = (i >= -8 && i < 0) || i == 23;
        const bool second = i >= 0 && i <= 14 && (i & 1) == 0;
        if (shared(i, 19) != (first ? 19 + i : second ? 19 - i : 38)) return 6;
        const bool in_set = (i >= -4 && i <= 6 && (i & 1) == 0) ||
                            (i >= 49 && i <= 59 && (i & 1) != 0);
        if (distinct((i64)i, 7) != (in_set ? 8 : 6)) return 7;
        const bool low = i >= 0 && i <= 30 && (i & 1) == 0;
        const bool upper = (i >= 33 && i <= 57 && (i & 3) == 1) || i == 63;
        if (halves((u8)i, 7) != (low ? 8 : upper ? 6 : 7)) return 11;
    }
    if (distinct(0x100000002i64, 3) != 2 || effects(0x100000001u64, 77) != 77) return 8;
    if (visits != expected + 1) return 9;
    if (high(0x8000000000000004u64) != 0xff00336699663300u64 ||
        high(0x8000000000000001u64) != 0x23456789abcdef01u64 || high(1) != 1) return 10;
    return 0;
}

global u32 runtime_check(in u32 round) {
    return test_entry() == 0 && round < 3u32 ? 1u32 : 0u32;
}
