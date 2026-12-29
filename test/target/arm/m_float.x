// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union single { f32 value; u32 bits; };
union word { f64 value; u64 bits; };

static f64 number(u64 bits) {
    union word x;
    x.bits = bits;
    return x.value;
}

static u64 bits(f64 value) {
    union word x;
    x.value = value;
    return x.bits;
}

[[noinline]] global u64 sum(u64 a, u64 b) { return bits(number(a) + number(b)); }
[[noinline]] global u64 difference(u64 a, u64 b) { return bits(number(a) - number(b)); }
[[noinline]] global u64 product(u64 a, u64 b) { return bits(number(a) * number(b)); }
[[noinline]] global u64 quotient(u64 a, u64 b) { return bits(number(a) / number(b)); }
[[noinline]] global u64 scale(u64 a, u16 b) { return a * (u64)b; }
[[noinline]] global i32 truncate(f64 a) { return (i32)a; }
[[noinline]] global f64 convert(i32 a) { return (f64)a; }

// Second sites put all four operations in private routines at -Os.
global f64 more(f64 a, f64 b) { return (a + b) * (a - b) / b; }

[[noinline]] global u64 widen(u32 bits32) {
    union single x;
    x.bits = bits32;
    return bits((f64)x.value);
}

[[noinline]] global i64 whole(f32 a) { return (i64)a; }

global i32 test_main() {
    // A tie, then a sticky bit in the bottom word. Shift across 32 and 64.
    if (sum(0x3ff0000000000000u64, 0x3ca0000000000000u64) != 0x3ff0000000000000u64) return 1;
    if (sum(0x3ff0000000000000u64, 0x3ca0000000000001u64) != 0x3ff0000000000001u64) return 2;
    if (sum(0x3ff0000000000000u64, 0x3df0000000000000u64) != 0x3ff0000000100000u64) return 3;
    if (sum(0x3ff0000000000000u64, 0x3bf0000000000001u64) != 0x3ff0000000000000u64) return 4;
    if (difference(0x0010000000000000u64, 0x000fffffffffffffu64) != 1) return 5;
    if (difference(0, 0x7ff0000000001234u64) != 0x7ff8000000000000u64) return 6;
    if (product(0x3fffffffffffffffu64, 0x3fffffffffffffffu64) != 0x400ffffffffffffeu64) return 7;
    if (quotient(0x3ff0000000000000u64, 0x4008000000000000u64) != 0x3fd5555555555555u64) return 8;
    if (scale(0xffffffffffffffffu64, 65535) != 0xffffffffffff0001u64) return 9;
    if (truncate(convert(-2147483647) - 0.75f64) != -2147483647) return 10;
    if (widen(1) != 0x36a0000000000000u64) return 11;
    if (widen(0x80000000u32) != 0x8000000000000000u64) return 12;
    if (widen(0x7f800000u32) != 0x7ff0000000000000u64) return 13;
    if (whole(-4294967296.0f32) != -4294967296i64 || whole(-0.75f32) != 0) return 14;
    return 0;
}
