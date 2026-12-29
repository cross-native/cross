// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 gather(const u64 *a, const u64 *b, u32 index) {
    u32 low = (index >> 3u32) & 15u32;
    u32 high = (index >> 9u32) & 15u32;
    u64 x = a[low];
    u64 y = b[high];
    return x > y ? x - y : y + x;
}

[[noinline, runtime_only]]
global u64 mix(const u64 *p, u64 a, u64 b, u64 c) {
    u64 x = p[0];
    u64 y = x + 7;
    u64 z = (a >> 9u64) ^ (b + 3);
    return y ^ z ^ (c >> 12u64);
}

[[noinline, runtime_only]]
global u64 update(u64 *p, u64 *q, volatile u64 *seen, u64 [[atomic]] *cell) {
    u64 x = *p;
    *q = x + 1;
    u64 y = *p;
    *seen = y + 5;
    u64 old = $::atomic_load(cell, $::memory::relaxed);
    $::atomic_store(cell, old + *seen, $::memory::release);
    u64 after = $::atomic_load(cell, $::memory::acquire);
    return after + y;
}

[[noinline, runtime_only]]
global u64 choose(u64 x, u64 y, u64 a, u64 b) {
    static const label paths[2] = {choose::left, choose::right};
    u64 first = x < y ? a : b;
    u64 second = a > b ? x : y;
    u64 sum = first + second;
    goto paths[(x ^ y) & 1u64];
left:
    return sum ^ x;
right:
    return sum + y;
}

[[noinline, runtime_only]]
global u64 narrow(const u32 *p, u64 x, u64 y, u32 bits) {
    u64 first = (u64)(p[0] + 1u32);
    u64 second = p[2] + (bits >> 3u32);
    return x + y + (first ^ second);
}

[[noinline, runtime_only]]
global u64 place(const u64 *p, const u32 *q, u64 x, u64 y) {
    u64 left = (*p + 16) ^ x;
    u64 right = (u64)(*q + 3u32) ^ y;
    return left + right;
}

[[noinline, runtime_only]]
global u64 select_words(const u64 *p, u64 a, u64 b, u64 c) {
    u64 s = p[0];
    u64 t = s < a ? b : c;
    return (a < b ? s : c) ^ t;
}

[[noinline, runtime_only]]
global u64 fields(u64 *p, u64 *q, u32 bits) {
    u64 *left = p + ((bits >> 3u32) & 15u32) * 2u32;
    u64 *right = q + ((bits >> 9u32) & 15u32) * 2u32;
    return *left ^ *right;
}

[[noinline, runtime_only]]
global u64 independent(const u64 *p, u64 x, u64 y) {
    u64 a = p[1];
    u64 b = a ^ 3;
    u64 c = (x + 1) ^ (y + 10);
    return a > y ? b : c;
}

[[noinline, runtime_only]]
global u32 dot(const u32 *a, const u32 *b, u32 n, u32 c) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i = i + 1u32) {
        u32 x = a[i];
        u32 y = b[i];
        sum = sum + x * (y + c) + y * (x ^ c);
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 skip(const u32 *a, const u32 *b, u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i = i + 1u32) {
        if (a[i] == 2u32) continue;
        u32 y = b[i];
        sum = sum + y * (y + 1u32);
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 scaled(u32 a, u32 b, u32 c, u32 d, u32 e) {
    u32 shifted = a >> b;
    u32 factor = c * d;
    return (shifted ^ e) ^ (factor + 42u32);
}

[[noinline, runtime_only]]
global i32 outside(in i32 x, in i32 below, in i32 above) {
    i32 other = x < 0 ? below : above;
    return (u32)x > 91u32 ? other : x;
}

[[noinline, runtime_only]]
global i64 outside_wide(in i64 x, in i64 below, in i64 above) {
    i64 other = x >= 0 ? above : below;
    return (u64)x <= 307u64 ? x : other;
}

[[noinline, runtime_only]]
global i32 shared(in i32 x, in i32 below, in i32 above) {
    i32 other = x < 0 ? below : above;
    i32 value = (u32)x > 91u32 ? other : x;
    return value ^ other;
}

[[noinline, runtime_only]]
global i32 inside(in i32 x, in i32 below, in i32 above) {
    i32 other = x < 0 ? below : above;
    return (u32)x <= 91u32 ? other : x;
}

[[noinline, runtime_only]]
global i32 masked(in i32 x, in i32 y, in i32 cap) {
    i32 low = x < 0 ? 0 : cap;
    i32 first = (u32)x > 91u32 ? low : x;
    i32 high = y < 0 ? 0 : cap;
    i32 second = (u32)y > 91u32 ? high : y;
    return first ^ second;
}

[[noinline, runtime_only]]
global i64 masked_wide(in i64 x, in i64 below) {
    i64 other = x >= 0 ? 0 : below;
    return (u64)x <= 307u64 ? x : other;
}

[[noinline, runtime_only]]
global i32 dependent(in i32 x, in i32 y, in i32 a, in i32 b) {
    i32 cap = x < 50 ? a : b;
    i32 other = y < 0 ? 0 : cap;
    return (u32)y > 91u32 ? other : y;
}

global u32 test_main() {
    u64 a[16] = {7, 8, 0x100000003u64, 12};
    u64 b[16] = {9, 10, 11, 13};
    if (gather(a, b, 1552) != 0xfffffff6u64) return 1;
    if (gather(a, b, 520) != 18) return 2;
    if (mix(a, 1024, 9, 4096) != 1) return 3;
    volatile u64 seen = 0;
    u64 [[atomic]] cell = 2;
    if (update(a, a, &seen, &cell) != 23 || seen != 13 || cell != 15) return 4;
    if (choose(7, 5, 11, 12) != (17u64 ^ 7u64)) return 5;
    if (choose(4, 9, 10, 3) != 23) return 6;
    u32 words[3] = {0xffffffffu32, 99, 4};
    if (narrow(words, 0x100000000u64, 7, 32) != 0x10000000fu64) return 7;
    if (place(a, words, 3, 0x100000000u64) != 0x10000001du64) return 8;
    if (select_words(a, 10, 11, 5) != 3) return 9;
    if (select_words(a, 7, 6, 5) != 0) return 10;
    if (fields(a, b, 520) != 0x100000008u64) return 11;
    if (independent(a, 9, 2) != 11 || independent(a, 3, 13) != 19) return 12;
    u32 left[7] = {1, 2, 3, 4, 5, 6, 7};
    u32 right[7] = {3, 4, 5, 6, 7, 8, 9};
    if (dot(left, right, 7, 4) != 432 || dot(left, right, 0, 4) != 0) return 13;
    if (scaled(48, 2, 3, 5, 9) != 60) return 14;
    if (skip(left, right, 3) != 42) return 15;
    if (outside((i32)0x80000000u32, 17, 35) != 17 || outside(-1, 17, 35) != 17 ||
        outside(0, 17, 35) != 0 || outside(91, 17, 35) != 91 ||
        outside(92, 17, 35) != 35 || outside(0x7fffffff, 17, 35) != 35) return 16;
    if (outside_wide((i64)0x8000000000000000u64, -9, 12) != -9 ||
        outside_wide(-1, -9, 12) != -9 || outside_wide(0, -9, 12) != 0 ||
        outside_wide(307, -9, 12) != 307 || outside_wide(308, -9, 12) != 12 ||
        outside_wide(0x7fffffffffffffffi64, -9, 12) != 12) return 17;
    if (shared(5, 8, 12) != 9 || shared(-1, 8, 12) != 0) return 18;
    if (inside(5, 8, 12) != 12 || inside(-1, 8, 12) != -1) return 19;
    if (masked(-1, 91, 35) != 91 || masked(0, 92, 35) != 35 ||
        masked(92, (i32)0x80000000u32, 17) != 17 || masked(2, 4, 35) != 6) return 20;
    if (masked_wide((i64)0x8000000000000000u64, -9) != -9 ||
        masked_wide(-1, 12) != 12 || masked_wide(307, 19) != 307 ||
        masked_wide(308, 19) != 0 || masked_wide(0x7fffffffffffffffi64, 19) != 0) return 21;
    if (dependent(49, 92, 7, 8) != 7 || dependent(50, 92, 7, 8) != 8 ||
        dependent(11, -1, 7, 8) != 0) return 22;
    return 0;
}
