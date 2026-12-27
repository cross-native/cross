// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 compact(u32 a, u32 b, u32 c) {
    a += 91;
    a ^= b;
    a *= c;
    return a >> 3;
}

[[noinline]] global u64 carry(u64 a, u64 b) {
    return (a + b) ^ 5;
}

[[noinline]] global u32 guarded(u32 x, u32 n) {
    if (n == 0) {
        x += 7;
        x ^= 4;
        x >>= 2;
    }
    return x;
}

global volatile u32 input = 1;

global i32 test_main() {
    if (compact(input, 2, 8) != 94) return 1;
    if (carry(0xffffffffu64, input) != 0x100000005u64) return 2;
    if (guarded(13, input) != 13 || guarded(13, input - 1) != 4) return 3;
    return 0;
}
