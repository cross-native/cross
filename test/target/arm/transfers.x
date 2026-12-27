// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 load(u32 i, u32 j, const u64 *a) {
    return *a;
}
[[noinline]] global void store(u64 x, u64 *a) {
    *a = x;
}
[[noinline]] global u64 combine(const u64 *a) {
    return a[0] + a[1];
}
[[noinline]] global u64 spill(u64 x, u64 y) {
    u64 b[2] = {x, y};
    return combine(b);
}
[[noinline]] global u64 last(u64 x, u64 y, u64 z) {
    return z;
}
[[noinline]] global u64 twice(u32 i, u32 j, const volatile u64 *a) {
    return *a;
}

global u64 pair[2] = {0x13456789abcdu64, 11};
global i32 test_main() {
    if (load(1, 2, pair) != 0x13456789abcdu64) return 1;
    if (spill(pair[0], pair[1]) != 0x13456789abd8u64) return 2;
    store(0xfdaabbccddee1122u64, pair);
    if (twice(1, 2, pair) != 0xfdaabbccddee1122u64) return 3;
    return last(33, 34, pair[0]) != 0xfdaabbccddee1122u64;
}
