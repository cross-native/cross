// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Operations whose operands a loop does not change run once, in front of it:
// divisions, choices, floating arithmetic and conversions. A division by zero
// that the source never reaches must not run there either. test_entry returns
// zero when every result is right.

[[noinline]] global void quotient(u32 *p, u32 n, u32 k, u32 m) { for (u32 i = 0; i < n; ++i) p[i] += k / m; }
[[noinline]] global void remainder(i32 *p, i32 n, i32 k, i32 m) { for (i32 i = 0; i < n; ++i) p[i] ^= k % m; }
[[noinline]] global void choice(u32 *p, u32 n, i32 k) { for (u32 i = 0; i < n; ++i) p[i] += k > 3 ? 1301u32 : 77u32; }
[[noinline]] global void product(f32 *p, u32 n, f32 a, f32 b) { for (u32 i = 0; i < n; ++i) p[i] *= a * b; }
[[noinline]] global void ratio(f32 *p, u32 n, f32 a, f32 b) { for (u32 i = 0; i < n; ++i) p[i] += a / b; }
[[noinline]] global void converted(f32 *p, u32 n, i32 k) { for (u32 i = 0; i < n; ++i) p[i] *= (f32)k; }
[[noinline]] global void truncated(i32 *p, u32 n, f32 a) { for (u32 i = 0; i < n; ++i) p[i] += (i32)a; }
[[noinline]] global void larger(f32 *p, u32 n, f32 a, f32 b) { for (u32 i = 0; i < n; ++i) p[i] += a > b ? a : b; }

// The divisor is zero whenever the division does not run.
[[noinline]] global void tested(u32 *p, u32 n, u32 k, u32 m) {
    for (u32 i = 0; i < n; ++i) if (m != 0) p[i] += k / m;
}
[[noinline]] global u32 left(const u32 *p, u32 n, u32 k, u32 m) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        if (p[i] == 9) return sum;
        sum += k / m;
    }
    return sum + 1u32;
}
global volatile u32 calls;
[[noinline]] global u32 stop(u32 m) { ++calls; return m == 0; }
[[noinline]] global u32 asked(u32 n, u32 k, u32 m) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        if (stop(m) != 0) break;
        sum += k / m;
    }
    return sum;
}
[[noinline]] global u32 nested(u32 *p, u32 rows, u32 n, u32 k, u32 m) {
    u32 sum = 0;
    for (u32 r = 0; r < rows; ++r) for (u32 i = 0; i < n; ++i) sum += p[i] * (k / m) + r;
    return sum;
}

global i32 test_entry() {
    u32 words[5] = {1, 2, 3, 4, 5};
    i32 ints[5] = {-1, 2, -3, 4, 5};
    f32 reals[5] = {1.0, 2.0, 3.0, 4.0, 5.0};
    quotient(words, 5, 100, 7);
    quotient(words, 0, 100, 0);
    if (words[0] != 15 || words[4] != 19) return 1;
    remainder(ints, 5, -100, 7);
    remainder(ints, 0, 1, 0);
    if (ints[0] != (-1 ^ -2) || ints[4] != (5 ^ -2)) return 2;
    choice(words, 5, 4);
    choice(words, 4, 3);
    if (words[0] != 15 + 1301 + 77 || words[4] != 19 + 1301) return 3;
    product(reals, 5, 0.5f32, 8.0f32);
    if (reals[0] != 4.0f32 || reals[4] != 20.0f32) return 4;
    ratio(reals, 5, 3.0f32, 4.0f32);
    if (reals[0] != 4.75f32 || reals[4] != 20.75f32) return 5;
    converted(reals, 4, -2);
    if (reals[0] != -9.5f32 || reals[4] != 20.75f32) return 6;
    truncated(ints, 5, -2.75f32);
    if (ints[0] != (-1 ^ -2) - 2 || ints[4] != (5 ^ -2) - 2) return 7;
    larger(reals, 5, 1.5f32, -2.0f32);
    if (reals[0] != -8.0f32 || reals[4] != 22.25f32) return 8;
    const u32 before = words[2];
    tested(words, 5, 50, 0);
    if (words[2] != before) return 9;
    tested(words, 5, 50, 6);
    if (words[2] != before + 8) return 10;
    u32 marks[4] = {9, 1, 1, 1};
    if (left(marks, 4, 10, 0) != 0) return 11;
    marks[0] = 2;
    if (left(marks, 4, 10, 3) != 13) return 12;
    if (asked(6, 10, 0) != 0 || asked(6, 10, 5) != 12 || calls != 7) return 13;
    if (nested(marks, 3, 0, 1, 0) != 0 || nested(marks, 2, 4, 12, 4) != 34) return 14;
    return 0;
}

global i32 test_main() { return test_entry(); }
