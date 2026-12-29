// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 adjacent(const u64 *a, u32 n) {
    return a[n] + a[n + 1];
}

[[noinline]] global u32 first(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *a++; while (--n);
    return h;
}

[[noinline]] global u32 next(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *++a; while (--n);
    return h;
}

[[noinline]] global u32 prior(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *--a; while (--n);
    return h;
}

// A32 has no scaled index for halfwords, so both streams advance.
[[noinline]] global i32 halves(const i16 *a, const i16 *b, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

global i16 lanes[4] = {-2, 3, 400, -5};
global u32 data[4] = {2, 3, 4, 5};
global u64 pair[2] = {0x13456789abcdu64, 11};

global i32 test_main() {
    if (adjacent(pair, 0) != 0x13456789abd8u64) return 1;
    if (first(data, 3) != 194 || next(data, 3) != 225) return 2;
    if (halves(lanes, lanes + 1, 3) != -6 + 1200 - 2000 || halves(lanes, lanes, 0) != 0) return 3;
    return prior(data + 3, 3) != 242;
}
