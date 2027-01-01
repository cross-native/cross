// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile i32 word = 10;
[[noinline]] global i32 pick(i32 a, i32 b, i32 c) { return a != 0 ? b : c; }
[[noinline]] global i32 change(i32 n) {
    word = pick(n, word, 9);
    return word + n + 1;
}
[[noinline]] global i32 from_half(in const i16 *v) { return *v; }
[[noinline]] global u32 from_byte(in const u8 *v) { return *v; }
[[noinline]] global bool same(u32 a, u32 b) { return a == b; }

[[noinline]] global u32 sum_bytes(in const u8 *p) {
    return (u32)p[1] + p[7] + p[13] + (p[7] ^ p[1]);
}

[[noinline]] global i32 distant(u8 n) {
    volatile u8 a[3000];
    a[0] = 53;
    a[2999] = n;
    return pick(n, a[0], 9) + a[2999];
}

[[noinline]] global u32 small_slot(u8 n) {
    volatile u8 data[5000];
    volatile u32 count = 5;
    data[n] = n;
    return count + data[n];
}

global i32 test_main() {
    if (small_slot(8) != 13) return 5;
    u8 bytes[14] = {0};
    bytes[1] = 2;
    bytes[7] = 3;
    bytes[13] = 5;
    if (sum_bytes(bytes) != 11) return 4;
    if (distant(3) != 56) return 3;
    i16 h = -32000;
    u8 b = 253;
    if (from_half(&h) != -32000 || !same(from_byte(&b), 253)) return 2;
    if (change(1) != 12) return 1;
    return change(0) != 10;
}
