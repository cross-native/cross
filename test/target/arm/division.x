// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 check_pair(u64 a, u64 b, u64 q, u64 r) {
    return a / b != q || a % b != r;
}

// Independent uses let the two helpers share the quotient.
[[noinline, runtime_only]] global u64 quotient(u64 a, u64 b) {
    return a / b;
}

[[noinline, runtime_only]] global u64 remainder(u64 a, u64 b) {
    return a % b;
}

[[noinline]] global i32 check_signed(i64 a, i64 b, i64 q, i64 r) {
    return a / b != q || a % b != r;
}

// The high word may itself need a quotient digit.
[[noinline]] global i32 check_word(u64 n, u32 d, u64 q, u32 r) {
    return n / d != q || (u32)(n % d) != r;
}

// A previous remainder is always less than the invariant divisor.
[[noinline]] global u32 reduce_words(u32 *a, u32 n, u32 d) {
    u32 r = 0;
    for (u32 i = 0; i < n; ++i) {
        u64 x = ((u64)r << 32) | a[i];
        a[i] = (u32)(x / d);
        r = (u32)(x % d);
    }
    return r;
}

[[noinline]] global void divide_each(i32 *a, i32 *r, u32 n, i32 d) {
    for (u32 i = 0; i < n; ++i) {
        i32 x = a[i];
        r[i] = x % d;
        a[i] = x / d;
    }
}

[[noinline]] global u32 word_pair(u32 n, u32 d) {
    return n / d ^ n % d;
}

global i32 test_main() {
    u64 last = 0xffffffffffffffffu64;
    if (check_pair(0, last, 0, 0) || check_pair(7, 8, 0, 7)) return 1;
    if (check_pair(last, 1, last, 0) || check_pair(last, last, 1, 0)) return 2;
    if (check_pair(last, 0x100000001u64, 0xffffffffu64, 0)) return 3;
    if (check_pair(0x8000000000000001u64, 0x80000000u64, 0x100000000u64, 1)) return 4;
    if (check_signed(-0x100000002i64, 3, -1431655766, 0)) return 5;
    if (check_signed(-17, 3, -5, -2) || check_signed(17, -3, -5, 2)) return 6;
    if (check_word(last, 1, last, 0) ||
        check_word(last, 0xffffffffu32, 0x100000001u64, 0)) return 7;
    if (check_word(0x7fffffffffffffffu64, 0x80000000u32, 0xffffffffu32, 0x7fffffffu32) ||
        check_word(0x80000000ffffffffu64, 0x80000001u32, 0xffffffffu32, 0x80000000u32)) return 8;
    for (u32 i = 0; i < 32; ++i) {
        u32 bit = 1u32 << i;
        for (u32 j = 0; j < 3; ++j) {
            u32 d = bit + j - 1;
            if (!d) continue;
            u64 n = ((u64)d << 32) - 1;
            if (check_word(n, d, 0xffffffffu32, d - 1) ||
                check_word(n + 1, d, 0x100000000u64, 0)) return 9;
        }
    }
    u32 a[3] = {0xfffffffeu32, 0xffffffffu32, 0};
    if (reduce_words(a, 3, 0xffffffffu32) != 0xfffffffeu32 ||
        a[0] || a[1] != 0xffffffffu32 || a[2] != 0xfffffffeu32) return 10;
    i32 x[4] = {-2147483647 - 1, -1, 7, 2147483647};
    i32 r[4];
    divide_each(x, r, 0, 0);
    divide_each(x, r, 4, -3);
    if (x[0] != 715827882 || x[1] || x[2] != -2 || x[3] != -715827882 ||
        r[0] != -2 || r[1] != -1 || r[2] != 1 || r[3] != 1) return 11;
    divide_each(x, r, 4, -2147483647 - 1);
    if (x[0] || x[3] || r[0] != 715827882 || r[3] != -715827882) return 12;
    if (word_pair(0xffffffffu32, 1) != 0xffffffffu32 ||
        word_pair(0xffffffffu32, 0x80000000u32) != 0x7ffffffeu32 ||
        word_pair(311, 3) != (103 ^ 2) || word_pair(2, 3) != 2) return 13;
    if (quotient(15, 3) != 5 || remainder(15, 3) || remainder(16, 3) != 1) return 14;
    if (quotient(7, 7) != 1 || remainder(7, 7) || remainder(7, 8) != 7) return 15;
    if (quotient(0xffffffffu32, 1) != 0xffffffffu32 ||
        remainder(0xffffffffu32, 0x100000000u64) != 0xffffffffu32 ||
        remainder(last, 0x100000000u64) != 0xffffffffu32) return 16;
    // The highest word divisor requires the carry out of the trial.
    if (check_word(0xfffffffeffffffffu64, 0xffffffffu32, 0xffffffffu64, 0xfffffffeu32)) return 17;
    if (check_pair(last, 0x8000000000000001u64, 1, 0x7ffffffffffffffeu64)) return 18;
    if (check_signed(-0x7fffffffffffffffi64, -0x100000000i64, 0x7fffffff, -0xffffffffi64)) return 19;
    return 0;
}
