// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u128 both(u64 x, u64 y) { return (u128)x * y; }
[[noinline]] global i128 signed_both(i64 x, i64 y) { return (i128)x * y; }
[[noinline]] global u64 small(u32 x, u32 y) { return (u64)x * y; }

global i32 test_entry() {
    u64 m = ~0u64;
    u128 p = both(m, m);
    if ((u64)p != 1 || (u64)(p >> 64) != m - 1) return 1;
    i128 q = signed_both(-3, 0x7fffffffffffffffi64);
    if ((u64)q != 0x8000000000000003u64 || (i64)(q >> 64) != -2) return 2;
    if (small(~0u32, ~0u32) != 0xfffffffe00000001u64) return 3;
    return 0;
}

global i32 test_main() { return test_entry(); }
