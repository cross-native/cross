// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]]
static u16 high_half(in u32 word) {
    return (u16)(word >> 16);
}

[[runtime_only, noinline]]
global u32 read_half(in u32 word) {
    return (u32)high_half(word) + 1u32;
}

[[runtime_only, noinline]]
global u32 positive_remainder(in u32 word, in i32 divisor) {
    return (u32)(u16)((i32)(word & 65535u32) % divisor);
}

[[runtime_only, noinline]]
global u32 negative_remainder(in i32 value, in i32 divisor) {
    return (u32)(u16)(value % divisor);
}

[[runtime_only, noinline]]
global u32 narrow_and(in u32 word, in u32 mask) {
    return (u32)(u16)(word & (mask >> 16));
}

global u32 test_entry() {
    if (read_half(0xffff8276u32) != 65536u32) return 1u32;
    if (read_half(0x1234fedcu32) != 4661u32) return 2u32;
    if (positive_remainder(0xdeadfffdu32, -32769) != 32764u32) return 3u32;
    if (positive_remainder(0xdeadfffdu32, 100000) != 65533u32) return 4u32;
    if (negative_remainder(-65538, 32769) != 0u32) return 5u32;
    if (negative_remainder(-65535, -4) != 65533u32) return 6u32;
    if (narrow_and(0xfedcff00u32, 0xffff6789u32) != 65280u32) return 7u32;
    return 0u32;
}
