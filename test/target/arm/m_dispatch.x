// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 dispatch(u64 x, u32 b) {
    u64 n = x & 7u64;
    if (n == 0u64) return b + 31;
    if (n == 1u64) return b ^ 3;
    if (n == 2u64) return b * 7;
    if (n == 3u64) return b >> 7;
    if (n == 4u64) return b - 7;
    if (n == 5u64) return b & 3;
    if (n == 6u64) return b << 3;
    return b ^ 777;
}
global i32 test_main() {
    u64 h = 0xfedcba9800000000u64;
    return dispatch(h, 130) != 161 || dispatch(h + 4, 130) != 123 || dispatch(h + 7, 130) != 907;
}
