// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 full_product(u32 a, u32 b) { return (u64)a * b; }
[[noinline]] global i64 signed_product(i32 a, i32 b) { return (i64)a * b; }
[[noinline]] global u32 scaled(u32 a, u32 b, u32 c) { return a * b + c; }
[[noinline]] global i32 ratio(i32 a) { return a / 13; }
[[noinline]] global u32 digits(u32 a) { return a / 10; }
[[noinline]] global u64 large(u64 a) { return a / 10u64; }
[[noinline]] global i32 rounded(i32 a) { return a / 32768; }

[[noinline]] global u64 quotient_rest(u64 n, u64 d) { return n / d + n % d; }

global volatile u32 max_word = 0xffffffffu32;

global i32 test_main() {
    if (full_product(max_word, 0xfffffffeu32) != 0xfffffffd00000002u64) return 1;
    if (signed_product(-(i32)(max_word >> 1), 17) != -36507221999i64) return 7;
    if (scaled(max_word, 17, 13) != 0xfffffffcu32) return 2;
    if (ratio(-(i32)(max_word >> 1)) != -165191049 || ratio(25) != 1) return 3;
    if (digits(max_word) != 429496729 || digits(9) != 0) return 4;
    if (large(((u64)max_word << 32) | max_word) != 1844674407370955161u64) return 5;
    if (rounded(-(i32)(max_word >> 17)) != 0 || rounded(-32769) != -1) return 6;
    if (quotient_rest(0x1122334455667788u64, max_word) != 0x77aade10u64) return 8;
    return 0;
}
