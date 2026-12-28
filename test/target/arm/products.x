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

[[noinline]] global i64 dot(i32 a, i32 b, i32 c, i32 d) {
    return (i64)a * b + (i64)c * d;
}
[[noinline]] global u64 accumulate(u64 value, u32 a, u32 b) { return value + (u64)a * b; }
[[noinline]] global u64 dual(u32 a, u32 b, u32 c, u32 d) { return (u64)a * b + c + d; }

[[noinline]] global u64 table_index(u64 bits) { return bits % (1 << 7); }
[[noinline]] global i64 divide_scale(i64 n) { return n / (1 << 13); }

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
    if (dot(-3, 17, (i32)(max_word >> 1), -5) != -10737418286i64) return 9;
    if (accumulate(0x200000000u64, max_word, max_word) != 1) return 10;
    if (dual(max_word, max_word, max_word, max_word) != 0xffffffffffffffffu64) return 11;
    if (table_index(0x12345678abcdef01u64) != 1 || table_index(max_word) != 127) return 12;
    if (divide_scale(-8193) != -1 || divide_scale(0x200000000i64) != 1048576) return 13;
    return 0;
}
