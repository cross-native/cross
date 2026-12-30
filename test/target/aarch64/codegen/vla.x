// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("aapcs64"), runtime_only, noinline]]
static u32 sum_ten(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e,
                  in u32 f, in u32 g, in u32 h, in u32 i, in u32 j) {
    return a + b + c + d + e + f + g + h + i + j;
}

[[always_inline]]
static u32 fill(in u32 n) {
    volatile u32 cells[n];
    cells[0] = 5u32;
    cells[n - 1u32] = 7u32;
    return cells[0] + cells[n - 1u32];
}

[[abi("aapcs64"), runtime_only, noinline]]
static u32 arrays(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e,
                  in u32 f, in u32 g, in u32 h, in u32 i, in u32 n) {
    stack volatile u32 fixed[32];
    fixed[0] = a;
    fixed[31] = i;
    uptr initial = $::stack_address();
    u32 total = 0u32;
    for (u32 index = 0u32; index < 3u32; index += 1u32) {
        [[aligned(64)]] stack volatile u8 bytes[n];
        if (((uptr)bytes & 63uptr) != 0uptr) return 0u32;
        uptr outer = $::stack_address();
        if (outer >= initial) return 0u32;
        bytes[0] = 11u8;
        bytes[n - 1u32] = 13u8;
        {
            stack volatile u32 words[n];
            words[0] = 17u32;
            words[n - 1u32] = 19u32;
            if ($::stack_address() >= outer) return 0u32;
            // Outgoing stack arguments remain below both live arrays.
            if (sum_ten(a, b, c, d, e, f, g, h, i, n) != 45u32 + n) return 0u32;
            if (fill(n) != 12u32) return 0u32;
            total += words[0] + words[n - 1u32];
        }
        if ($::stack_address() != outer) return 0u32;
        total += bytes[0] + bytes[n - 1u32];
    }
    if ($::stack_address() != initial || fixed[0] != a || fixed[31] != i) return 0u32;
    return total;
}

[[noinline]] global u32 narrow_bounds(u32 n) {
    volatile u32 bytes[(u8)n];
    volatile u32 halves[(i16)n];
    bytes[0] = 19u32;
    halves[2] = 7u32;
    return bytes[0] + halves[2];
}

[[noinline, abi("aapcs64")]]
global u64 fixed_input(u64 a "x0", u64 n "x16") -> "x0" {
    [[aligned(64)]] volatile u64 words[17000];
    volatile u32 temp[(a & 3) + 2];
    temp[1] = (u32)a;
    words[16999] = n;
    return words[16999] + (u64)temp[1];
}

// The bounded allocation preserves the flags that selected its size.
// A debug anchor for the allocation must not force a second comparison.
[[noinline, abi("aapcs64")]]
global u64 bounded(in i32 n, in u8 bound) {
    volatile u64 cells[n < bound ? bound : 1];
    if (n < bound) {
        cells[bound - 1] = (u64)n;
        return cells[bound - 1];
    }
    return 0;
}

global u32 test_main() {
    volatile u64 value = 39;
    if (bounded(5, 9) != 5 || bounded(9, 9) != 0) return 4u32;
    if (fixed_input(3, value) != 42) return 3u32;
    if (narrow_bounds(0x80000003u32) != 26u32) return 2u32;
    return arrays(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32, 267u32) != 180u32;
}
