// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Constants that go on the stack for a call. test_entry returns zero when
// every callee received them.

[[noinline, runtime_only]]
global u64 weigh(u32 a, u64 b, u32 c, u64 d, u32 e, u64 f, u32 g, u64 h, u8 i, i16 j, i64 k, u64 l) {
    return a + b * 2 + c * 3 + d * 5 + e * 7 + f * 11 + g * 13 + h * 17 + i * 19u64 + (u64)(j + 1000) * 23 +
           (u64)(k + 5000000000) + l;
}

[[noinline, runtime_only]]
global u64 constants(u32 x) {
    return weigh(1, 2, 3, 4, 5, 6, 7, 8, 255, -9, -3000000, 0x123456789a) + weigh(x, 2, 3, 4, 5, 6, 0, 0, 1, 2, -3, x);
}

[[noinline, runtime_only]]
global u64 chosen(u32 x) {
    return weigh(1, 2, 3, 4, 5, 6, x ? 7 : 9, 8, (u8)x, 0, 0, 0);
}

global u32 test_entry() {
    // 1 + 4 + 9 + 20 + 35 + 66 is 135.
    const u64 first = 135 + 91 + 136 + 255 * 19 + 991 * 23 + (5000000000 - 3000000) + 0x123456789a;
    const u64 second = 134 + 6 + 19 + 1002 * 23 + (5000000000 - 3) + 6;
    if (constants(6) != first + second) return 1;
    if (chosen(3) != 135 + 91 + 136 + 57 + 23000 + 5000000000) return 2;
    if (chosen(0) != 135 + 117 + 136 + 23000 + 5000000000) return 3;
    return 0;
}

global u32 test_main() { return test_entry(); }
