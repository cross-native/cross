// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 opaque_bits(in u64 bits) { return bits; }

[[noinline]] global u64 widen_after_call(in u64 bits, in u32 delta) {
    const u32 word = (u32)opaque_bits(bits) + delta;
    const u64 widened = (u64)word;
    return widened * 0x100000003u64 + (u64)(word >> 3);
}

[[noinline]] global u64 truncate_call_result(in u64 bits) {
    const u32 word = (u32)opaque_bits(bits);
    return (u64)word * 0x100000003u64;
}

// Exercise the outcomes of comparisons sharing a masked selector.
[[noinline]] global u64 masked_cases(in u64 value, in u64 seed) {
    const u64 key = value & 3u64;
    if (key == 0u64) return seed + value;
    if (key == 1u64) return seed ^ (value << 1);
    if (key == 2u64) return seed + value * 3u64;
    return seed ^ (value >> 2);
}

[[noinline]] global u64 live_low_mask(in const u64 *data, in uptr count) {
    u64 sum = 0u64;
    for (uptr i = 0; i < count; ++i) {
        const u64 word = data[i];
        sum += ((word & 7u64) * 13u64) ^ (word >> 5);
    }
    return sum;
}

[[noinline]] global u64 widen_bmi_shift(in u32 word, in u32 amount) {
    const u32 shifted = word >> amount;
    return ((u64)shifted << 32) ^ (u64)shifted;
}

global u32 test_entry() {
    if (widen_after_call(0xf345678987654321u64, 0x07654320u32) !=
        0x8eca8642be38e38bu64) return 1u32;
    if (widen_after_call(0xfffffffffffffffeu64, 9u32) !=
        0x700000015u64) return 2u32;
    if (truncate_call_result(0xfeedabcd00000005u64) != 0x50000000fu64) return 3u32;
    if (masked_cases(0x100000008u64, 7u64) != 0x10000000fu64) return 4u32;
    if (masked_cases(0x100000009u64, 7u64) != 0x200000015u64) return 5u32;
    if (masked_cases(0x10000000au64, 7u64) != 0x300000025u64) return 6u32;
    if (masked_cases(0x10000000bu64, 7u64) != 0x40000005u64) return 7u32;
    const u64 words[3] = { 0x100000000u64, 0x200000001u64, 0xabcdef9876543217u64 };
    if (live_low_mask(words, 3) != 0x55e6f7cdbb2a1d8u64) return 8u32;
    if (widen_bmi_shift(0x80000000u32, 0u32) != 0x8000000080000000u64) return 9u32;
    if (widen_bmi_shift(0xffffffffu32, 20u32) != 0x00000fff00000fffu64) return 10u32;
    return 0u32;
}
