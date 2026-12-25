// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls whose arguments take more registers than they leave: the address of
// an indirect callee then borrows the register of a value that lives across
// the call, and 64-bit arguments are joined from halves on both sides of a
// branch and after it. The expected values come from a C reference.

typedef u64 (*Many)(f32, u32, f64, i32, i64, u32, u64, i64, f64, i64);

[[noinline]]
static u64 left(f32 a, u32 b, f64 c, i32 d, i64 e, u32 f, u64 g, i64 h, f64 i, i64 j) {
    return (u64)(i32)a + b * 3 + (u64)(i32)c + (u64)d * 5 + (u64)e * 7 + f * 11 + g * 13 +
           (u64)h * 17 + (u64)(i32)i + (u64)j * 19;
}

[[noinline]]
static u64 right(f32 a, u32 b, f64 c, i32 d, i64 e, u32 f, u64 g, i64 h, f64 i, i64 j) {
    return (u64)(i32)a * 2 + b * 5 + (u64)(i32)c + (u64)d * 7 + (u64)e * 3 + f * 13 + g * 11 +
           (u64)h * 19 + (u64)(i32)i + (u64)j * 17;
}

static const Many table[2] = { left, right };

[[noinline, runtime_only]]
global u32 across(u32 n, i32 a, i32 b, const u32 *p, i32 c, u32 d, u32 e, u32 f, i32 g, u32 h,
                  i32 i, i32 j, u32 k) {
    u32 sum = p[0];
    if (sum & 8) {
        const u64 v = table[g & 1]((f32)(i32)(p[1] & 1023), k, 185.0, c, 2, sum, 3, 0, 136.0,
                                   (i64)((u32)a ^ p[1]));
        sum += (u32)v ^ (u32)(v >> 32);
    }
    return sum + n + (u32)a * 3 + (u32)b * 5 + p[2] + (u32)c * 7 + d + e * 9 + f + (u32)g * 11 +
           h + (u32)i * 13 + (u32)j + k;
}

[[noinline]]
static u32 first(u32 a, i64 y) { return a * 3 + (u32)y + (u32)((u64)y >> 32); }

[[noinline]]
static u32 second(i64 y, u32 b, i32 c) { return b * 5 ^ (u32)y ^ (u32)((u64)y >> 32) + (u32)c; }

[[noinline, runtime_only]]
global u32 joined(u32 a, u32 b, u32 c) {
    const i64 y = (i64)((u64)b * 0x100000001 ^ c);
    u32 r;
    if (c & 8) {
        r = first(a, y);
    } else {
        r = second(y, b, (i32)c);
    }
    return r ^ first(c, (i64)((u64)a - (u64)y)) + second(y, r, 7);
}

global u32 test_entry() {
    const u32 data[3] = { 9, 700, 5 };
    u32 failures = 0;
    if (across(1, 2, 3, data, 4, 5, 6, 7, 0, 9, 10, 11, 12) != 14859) failures |= 1;
    if (across(1, 2, 3, data, 4, 5, 6, 7, 1, 9, 10, 11, 12) != 14202) failures |= 2;
    if (joined(0x12345678, 0x9abcdef0, 8) != 2503646742) failures |= 4;
    if (joined(0x12345678, 0x9abcdef0, 6) != 4238083236) failures |= 8;
    return failures;
}

global u32 test_main() { return test_entry(); }
