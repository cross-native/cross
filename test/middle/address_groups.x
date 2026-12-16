// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 pairs(in u8 *dst, in const u8 *a, in const u8 *b, in i32 n) {
    i32 i = 1;
    for (; i < n; ++i) {
        dst[2 * i - 1] = a[i] + b[i];
        dst[2 * i] = a[i] - b[i];
    }
    return i;
}

[[noinline]] global i32 reverse(in u8 *dst, in const u8 *a, in i32 n) {
    for (; n > -3; --n) {
        dst[2 * n] = a[n + 1];
        dst[2 * n + 1] = a[n - 1];
    }
    return n;
}

[[noinline]] global u32 lookup(in const u8 *a, in const u8 *b, in const u8 *c,
                               in i32 offset, in i32 j) {
    u32 total = 0;
    for (i32 i = 0; i < 8; ++i, ++j)
        total += a[offset + i] + b[j] + c[j];
    return total + (u32)j;
}

[[noinline]] global u32 combine(in const u8 *p, in const u8 *q, in const u8 *r) {
    return *p + *q + *r;
}

[[noinline]] global u32 windows(in const u8 *a, in const u8 *b, in i32 stride, in i32 n) {
    u32 total = 0;
    for (i32 i = 0; i < n; i += stride)
        total += combine(&a[i], &a[i + 1], &b[i + 2]);
    return total;
}

[[noinline]] global u32 both(in const u8 *a, in const u8 *b, in u32 n) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) total += a[i] + b[i];
    for (u32 j = n; j > 0; --j) total += a[j - 1] + b[j];
    return total;
}

[[noinline]] global u32 ends(in const u8 *a, in const u8 *b, in i32 hi, in i32 lo, in u32 top) {
    u32 total = 0;
    for (i32 i = hi - 3; i < hi; ++i) total += a[hi - i] + b[i - hi + 3];
    for (i32 i = lo + 3; i > lo; --i) total += b[i - lo] + a[i - lo - 1];
    for (u32 i = top - 3; i != top; ++i) total += a[i + 4u32] + b[top - i];
    return total;
}

// Each input supplies two output lanes. Only the output needs i + 1.
[[noinline]] global void unpack_cells(in u32 *dst, in const u8 *packed) {
    for (i32 i = 0; i < 16; i += 2) {
        u32 pair = packed[1 + i / 2];
        dst[i] = pair & 15;
        dst[i + 1] = pair >> 4;
    }
}

[[noinline]] global u32 score(in u32 value, in i32 position) {
    return value + (u32)position;
}

// The checked lane number is also a call argument.
[[noinline]] global u32 checked_cells(in const u32 *src, in i32 n, in i32 limit) {
    u32 sum = 0;
    for (i32 i = 0; i < n; ++i) {
        i32 next = i + 1;
        if (next >= limit) break;
        sum += score(src[next], next);
    }
    return sum;
}

// The row's values must survive calls while the inner counter supplies
// column numbers as well as subscripts.
[[noinline]] global u32 row_scores(in const u32 *src, in i32 n) {
    u32 sum = 0;
    for (i32 row = 0; row < n; ++row) {
        const u32 *p = src + row;
        u32 a = p[0], b = p[1], c = p[2], d = p[3];
        u32 e = p[4], f = p[5], g = p[6], h = p[7];
        for (i32 i = 0; i < 3; ++i) {
            sum += score(p[i + 1] + p[i + 2], row + i);
        }
        sum += score(a + b + c + d + e + f + g + h, row);
    }
    return sum;
}

global volatile i32 high = 2147483647;
global volatile u32 maximum = 0xffffffffu32;

global u32 test_entry() {
    u8 a[12], b[12], d[21];
    for (i32 k = 0; k < 12; ++k) {
        a[k] = 30 + 2 * k;
        b[k] = 10 + k;
    }
    d[0] = 93;
    if (pairs(d, a, b, 0) != 1 || pairs(d, a, b, 11) != 11 || d[0] != 93) return 1;
    for (i32 k = 1; k < 11; ++k)
        if (d[2*k-1] != 40 + 3*k || d[2*k] != 20 + k) return 2;
    if (reverse(d + 4, a + 3, 5) != -3) return 3;
    for (i32 k = 0; k < 8; ++k)
        if (d[2*k] != 34 + 2*k || d[2*k+1] != 30 + 2*k) return 4;
    if (lookup(a + 2, b, b + 1, -1, 2) != 8 * 71 + 10) return 5;
    if (windows(a, b, 2, 9) != 5 * 94) return 6;
    if (both(a, b, 8) != 816 || both(a, b, 0) != 0) return 7;
    if (ends(a, b, high, -high - 1, maximum) != 399) return 8;
    u32 cells[16];
    unpack_cells(cells, a);
    for (i32 k = 0; k < 8; ++k)
        if (cells[2*k] != 2*k || cells[2*k + 1] != 2) return 9;
    for (i32 k = 0; k < 16; ++k) cells[k] = (u32)k;
    if (checked_cells(cells, 15, 6) != 30 || checked_cells(cells, 2, 16) != 6 ||
        checked_cells(cells, 4, 1) != 0) return 10;
    if (row_scores(cells, 3) != 192 || row_scores(cells, 0) != 0) return 11;
    return 0;
}
global u32 test_main() { return test_entry(); }
