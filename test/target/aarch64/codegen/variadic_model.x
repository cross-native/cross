// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
[[abi("counted")]] global u32 counted_probe(in u32 count, ...);
[[abi("counted")]] typedef u32 (*counted_pointer)(in u32 count, ...);
volatile u32 selector = 0u32;

global u32 test_main() {
    if (counted_probe(3u32, 0x123456789abcdef0u64, 0xfedcba9876543210u64) != 0u32) return 1u32;
    if (counted_probe(1u32) != 0u32) return 2u32;
    counted_pointer p = counted_probe;
    if (selector != 0u32) p = (counted_pointer)0;
    if (p(3u32, 0x123456789abcdef0u64, 0xfedcba9876543210u64) != 0u32) return 3u32;
    return 0u32;
}
