// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Pair { f64 x; f64 y; };

[[noinline]] global struct Pair multiply(struct Pair p) {
    p.x = p.y * p.x;
    return p;
}

[[noinline]] global f64 mix(i32 a, f32 f, f64 g, u32 b) { return (f64)a + (f64)f * g + (f64)b; }
[[noinline]] global void put_word(i32 *p, u32 i, f32 x) { p[i] = (i32)x; }
[[noinline]] global i32 keep_word(i32 *p, f64 x) {
    i32 n = (i32)x;
    *p = n;
    return n;
}
[[noinline]] global f32 as_float(u8 n) { return (f32)n; }
[[noinline]] global f32 round_word(u32 n) { return (f32)n; }
[[noinline]] global f64 sum_words(u32 a, u32 b) { return (f64)a + (f64)b; }
[[noinline]] global i32 signed_word(f32 x) { return (i32)x; }
// Callers do not pass what a private function does not read.
[[noinline]] static u32 unread(f64 x, u32 y) { return y + 1u32; }
[[noinline]] global u32 unsigned_word(f64 x) { return (u32)x; }
[[noinline]] global f64 signed_double(i64 x) { return (f64)x; }
[[noinline]] global f64 unsigned_double(u64 x) { return (f64)x; }
[[noinline]] global f64 divide(f64 x, f64 y) { return x / y; }
[[noinline]] global f64 root(f64 x) { return $::sqrt(x); }
[[noinline]] global i32 le(f64 x, f64 y) { return (i32)(x <= y); }
[[noinline]] global i32 compare(f64 x, f64 y) {
    if (x <= y) return 1;
    if (x >= y) return 2;
    if (x != y) return 3;
    return 4;
}

[[noinline, abi("sysv_ppc"), variadic(void *area "reg_save_area", u8 gp "gpr", u8 fp "fpr")]]
global i32 sysv(i32 a, ...) {
    if (gp != 1u8 || fp != 0u8) return -1;
    return ((i32 *)area)[1] + (i32)((f64 *)area)[4] + a;
}

[[noinline, abi("x"), variadic(u32 *g "gp_arg_area", f64 *f "fp_arg_area")]]
global i32 cross_args(i32 a, ...) {
    return (i32)*g + (i32)*f + a;
}

static struct { i32 pad; i32 (*call)(i32) [[abi("sysv_ppc")]]; } table;

// The call reads the condition bit before the address of its callee.
[[noinline]] global i32 through_pointer(i32 a) {
    f64 real = 19.5f64;
    return ((i32 (*)(i32, ...) [[abi("sysv_ppc")]])table.call)(a, 23, real);
}

global i32 test() {
    if (signed_double(-1i64) != -1.0f64 || signed_double(-4294967297i64) != -4294967297.0f64) return 10;
    if (signed_double(-9007199254740993i64) != -9007199254740992.0f64) return 11;
    if (unsigned_double(9007199254740995u64) != 9007199254740996.0f64) return 12;
    if (unsigned_double(0xffffffffffffffffu64) != 18446744073709551616.0f64) return 13;
    struct Pair p = {9.0f64, 3.5f64};
    p = multiply(p);
    if (p.x != 31.5f64 || p.y != 3.5f64) return 1;
    if (mix(-2, 2.0f32, 3.5f64, 4000000000u32) != 4000000005.0f64) return 2;
    if (unsigned_word(4000000000.9f64) != 4000000000u32 || unsigned_word(33.9f64) != 33u32) return 3;
    if (signed_word(-33.75f32) != -33) return 4;
    f64 n = divide(0.0f64, 0.0f64);
    if (compare(n, 4.0f64) != 3 || compare(0.0f64, n) != 3) return 5;
    if (compare(4.0f64, 4.0f64) != 1 || compare(6.0f64, -8.0f64) != 2) return 6;
    if (le(n, 0.0f64) || le(0.0f64, n) || !le(3.5f64, 4.0f64)) return 7;
    if (sysv(5, 23, 19.5f64) != 47 || cross_args(4, 23u32, 19.5f64) != 46) return 8;
    table.call = (i32 (*)(i32) [[abi("sysv_ppc")]])sysv;
    if (through_pointer(5) != 47) return 14;
    if (root(2.0f64) != 1.4142135623730951f64) return 9;
    if (unread(2.5f64, 6u32) + unread(1.0f64, 7u32) != 15u32) return 10;
    i32 words[2] = { 11, 22 };
    put_word(words, 1, -29.75f32);
    if (words[0] != 11 || words[1] != -29) return 15;
    if (keep_word(words, 42.75f64) != 42 || words[0] != 42) return 16;
    if (as_float(255) != 255.0f32 || round_word(16777217u32) != 16777216.0f32) return 18;
    if (sum_words(0xffffffffu32, 3u32) != 4294967298.0f64) return 17;
    return 0;
}

// A strict comparison must precede the store even when only a branch reads it.
global u32 before_branch(f32 x, f32 y, volatile u32 *flag) {
    bool less = x < y;
    *flag = 1;
    if (less) *flag = 2;
    return *flag;
}
