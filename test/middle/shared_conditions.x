// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One condition of a qualified bool type that several selects and branches
// read, in both arm orders, and that is returned, combined, tested in a
// loop, and read from a volatile object straight into an argument. test_entry returns zero when every result matches its expected
// value, and test_main is the same entry for the AArch64 startup. It runs
// with -fno-eval-calls, so that the calls run.

[[noinline]] global i32 two_selects(in i32 a, in i32 x, in i32 y) {
    const bool big = a > 7i32;
    const i32 k = big ? x : y;
    const i32 o = big ? -y : x;
    return k ^ o;
}
[[noinline]] global i32 two_selects_swapped(in i32 a, in i32 x, in i32 y) {
    const bool big = a > 7i32;
    const i32 k = big ? y : x;
    const i32 o = big ? x : -y;
    return k ^ o;
}
[[noinline]] global i32 select_branch(in i32 a, in i32 x, in i32 y) {
    const bool big = a > 7i32;
    i32 k = big ? x : y;
    if (big) k = k * y + 3i32;
    return k;
}
[[noinline]] global i32 select_branch_swapped(in i32 a, in i32 x, in i32 y) {
    const bool big = a > 7i32;
    i32 k = big ? y : x;
    if (big) k = k + 1i32;
    else k = k * y + 3i32;
    return k;
}
[[noinline]] global i32 branch_select(in i32 a, in i32 x, in i32 y) {
    const bool big = a > 7i32;
    i32 k = x;
    if (big) k = y;
    return big ? k + x : k - y;
}
// Constant arms become the extended condition.
[[noinline]] global i32 constant_arms(in i32 a) {
    const bool big = a > 7i32;
    const i32 k = big ? 1i32 : 0i32;
    const i32 m = big ? 0i32 : 8i32;
    return k + m;
}
[[noinline]] global i64 wide(in i64 a, in i64 x, in i64 y) {
    const bool big = a > 7i64;
    const i64 k = big ? x : y;
    const i64 o = big ? -y : x;
    return k ^ o;
}
[[noinline]] global u8 narrow(in u8 a, in u8 x, in u8 y) {
    const bool big = a > 7u8;
    const u8 k = big ? x : y;
    if (big) return k;
    return k ^ 0xffu8;
}
[[noinline]] global bool returned(in i32 a) {
    const bool big = a > 7i32;
    return big;
}
[[noinline]] global bool both(in i32 a, in i32 b) {
    const bool big = a > 7i32;
    return b > 0i32 && big;
}
[[noinline]] global i32 either(in i32 a, in i32 b) {
    const bool big = a > 7i32;
    return (b > 0i32 || big) ? 5i32 : 9i32;
}
volatile bool truth = (bool)1u8;

[[noinline]] global i32 parameter(in const bool big, in i32 x, in i32 y) {
    const i32 k = big ? x : -y;
    if (big) return k + 1i32;
    return k;
}
[[noinline]] global i32 volatile_condition(in i32 a, in i32 x) {
    volatile bool big = a > 7i32;
    const i32 k = big ? x : -x;
    if (big) return k + 1i32;
    return k;
}
[[noinline]] global i32 loop_condition(in i32 n, in i32 x) {
    const bool positive = x > 0i32;
    i32 s = 0i32;
    for (i32 i = 0i32; i < n; i = i + 1i32) {
        if (positive) s = s + i;
        else s = s - i;
    }
    return positive ? s : s - 1i32;
}

global u32 test_entry() {
    if (two_selects(8i32, 5i32, 3i32) != -8i32 || two_selects(7i32, 5i32, 3i32) != 6i32 ||
        two_selects(-100i32, 12i32, 9i32) != 5i32) return 1u32;
    if (two_selects_swapped(8i32, 5i32, 3i32) != 6i32 ||
        two_selects_swapped(7i32, 5i32, 3i32) != -8i32) return 2u32;
    if (select_branch(8i32, 5i32, 3i32) != 18i32 || select_branch(7i32, 5i32, 3i32) != 3i32)
        return 3u32;
    if (select_branch_swapped(8i32, 5i32, 3i32) != 4i32 ||
        select_branch_swapped(7i32, 5i32, 3i32) != 18i32) return 4u32;
    if (branch_select(8i32, 5i32, 3i32) != 8i32 || branch_select(7i32, 5i32, 3i32) != 2i32)
        return 5u32;
    if (constant_arms(8i32) != 1i32 || constant_arms(7i32) != 8i32) return 6u32;
    if (wide(8i64, 0x100000005i64, 3i64) != -4294967304i64 ||
        wide(7i64, 0x100000005i64, 3i64) != 4294967302i64) return 7u32;
    if (narrow(8u8, 5u8, 3u8) != 5u8 || narrow(7u8, 5u8, 3u8) != 252u8) return 8u32;
    if (!returned(8i32) || returned(7i32)) return 9u32;
    if (!both(8i32, 1i32) || both(8i32, 0i32) || both(7i32, 1i32)) return 10u32;
    if (either(8i32, 0i32) != 5i32 || either(7i32, 1i32) != 5i32 || either(7i32, 0i32) != 9i32)
        return 11u32;
    if (parameter((bool)1u32, 5i32, 3i32) != 6i32 || parameter((bool)0u32, 5i32, 3i32) != -3i32)
        return 12u32;
    if (volatile_condition(8i32, 5i32) != 6i32 || volatile_condition(7i32, 5i32) != -5i32)
        return 13u32;
    if (loop_condition(5i32, 1i32) != 10i32 || loop_condition(5i32, -1i32) != -11i32)
        return 14u32;
    if (parameter(truth, 5i32, 3i32) != 6i32) return 15u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
