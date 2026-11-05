// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bools that cset sets and more than one instruction reads: selects and a
// store, which read the flags that set the bool where they still hold
// (-fmachine-combine). test_main returns 0, or the number of the failed
// check.

volatile u64 zero = 0u64;

[[noinline]] static i32 both_selects(in i32 a, in i32 x, in i32 y) {
    const bool big = a + 0x100000i32 > 0x200000i32;
    const i32 kept = big ? x : y;
    const i32 other = big ? -y : x;
    return kept ^ other;
}

[[noinline]] static i32 stored(in i32 a, in i32 x, in i32 y, in bool *flag) {
    const bool big = a > 7i32;
    *flag = big;
    return big ? x : -y;
}

global u32 test_main() {
    const i32 z = (i32)zero;
    if (both_selects(0x100001i32 + z, 6i32 + z, 3i32 + z) != (6i32 ^ -3i32) ||
        both_selects(5i32 + z, 6i32 + z, 3i32 + z) != 5i32) {
        return 1u32;
    }
    bool flag = z != 0i32;
    if (stored(8i32 + z, 4i32 + z, 9i32 + z, &flag) != 4i32 || !flag) return 2u32;
    if (stored(7i32 + z, 4i32 + z, 9i32 + z, &flag) != -9i32 || flag) return 3u32;
    return 0u32;
}
