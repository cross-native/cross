// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u8 *advance(u8 *dst, const u8 *src, u32 n) {
    do { *dst++ = *src++; } while (--n);
    return dst;
}

[[noinline]] global u32 extract(u32 x) {
    if ((x & 0x1000u32) == 0) return (x & 255u32) + 23u32;
    return x & 65535u32;
}

[[noinline]] global void filter(u8 *cur, const u8 *raw, i32 start, i32 end) {
    for (i32 k = start; k < end; ++k) cur[k] = (u8)((raw[k] + cur[k-start]) & 255);
}

[[noinline]] global void retain(volatile u16 *dst, u32 value) {
    dst[0] = (u16)(value & 255u32);
    dst[1] = (u16)(value & 65535u32);
}

[[noinline]] global u32 combine(const u32 *p, const u32 *q, u32 n, u32 x, u32 y) {
    u32 a = 7, b = 11;
    for (u32 i = 0; i < n; ++i) {
        a = (a ^ p[i]) * x + y;
        b = (b + q[i]) * y + x;
        x += b ^ p[i];
        y += a ^ q[i];
    }
    return a ^ b ^ x ^ y;
}

// A row starts at an invariant offset. A column has a variable stride.
[[noinline]] global void rows(i32 *dst, const i16 *a, const i16 *b, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        for (u32 j = 0; j < n; ++j) {
            dst[i*n+j] = 0;
            for (u32 k = 0; k < n; ++k) dst[i*n+j] += (i32)a[i*n+k] * b[k*n+j];
        }
    }
}

// Branches on guard, round and sticky bits use the flags of
// the preceding low-register operation.
[[noinline]] global f32 plus(f32 x, f32 y) { return x + y; }

[[noinline]] global void clamp(const i32 *row, i16 *dest, u32 n) {
    do {
        i32 v = *row;
        *dest = v > 2047 ? 2047 : v < -2047 ? -2047 : (i16)v;
        row += 1;
        dest += 1;
    } while (--n);
}

[[noinline]] global void fill(u32 *dest, u32 a, u32 b, u32 n) {
    do {
        dest[0] = a;
        dest[1] = b;
        dest += 2;
    } while (--n);
}

global u8 src[6] = {250, 31, 52, 83, 175, 234};
global u8 dst[6];
global volatile u16 lanes[2];
global u32 data[6] = {11, 0x4000, 0x80708080u32, 212, 677, 4};
global volatile u32 count = 5;
global i32 test_main() {
    if (advance(dst, src, count + 1) != dst + 6) return 1;
    filter(dst, src, 2, 6);
    if (dst[0] != 250 || dst[1] != 31 || dst[2] != 46 || dst[3] != 114 ||
        dst[4] != 221 || dst[5] != 92) return 2;
    if (extract(0xaaaa80ffu32) != 278 || extract(0x55559977u32) != 0x9977) return 3;
    retain(lanes, 0xfeedabcdu32);
    if (lanes[0] != 0xcd || lanes[1] != 0xabcd) return 4;
    if (combine(data, data + 1, count, 31, 13) != 0x72c4191eu32) return 5;
    i16 a[9] = {1, 2, 3, 4, -5, 6, -7, 8, 9};
    i16 b[9] = {3, 2, 1, 0, 0, -2, 1, -1, 0};
    i32 values[9];
    rows(values, a, b, count - 2);
    if (values[0] != 6 || values[1] != -1 || values[2] != -3 ||
        values[3] != 18 || values[4] != 2 || values[5] != 14 ||
        values[6] != -12 || values[7] != -23 || values[8] != -23) return 6;
    if (plus(1.25f32, -1.25f32) != 0.0f32 || plus(-0.75f32, 1.25f32) != 0.5f32 ||
        plus(16777216.0f32, 3.0f32) != 16777220.0f32) return 7;
    i32 points[3] = {-3000, 223, 5001};
    clamp(points, a, count - 2);
    if (a[0] != -2047 || a[1] != 223 || a[2] != 2047) return 8;
    fill(data, 21, 49, count - 2);
    if (data[0] != 21 || data[3] != 49 || data[4] != 21 || data[5] != 49) return 9;
    return 0;
}
