// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 observe(in u32 *destination, in u64 left, in u64 right) {
    u64 value = left * right;
    *destination = (u32)value;
    return value;
}

[[noinline]] global u64 update(in u32 *destination, in u32 count, in u64 factor) {
    u64 carry = 0xfedcba9876543210u64;
    for (u32 i = 0; i < count; ++i) {
        u64 value = destination[i] * factor + carry;
        destination[i] = (u32)value;
        carry = value >> 32u32;
    }
    return carry;
}

[[noinline]] global u64 keep_low(in u32 *destination, in u64 left, in u64 right) {
    u64 value = left * right;
    u32 low = (u32)value;
    *destination = low;
    return value ^ low;
}

[[abi("sysv_abi")]] global i32 test_entry() {
    u32 low = 0u32;
    u64 product = 0xabcdef0123456789u64 * 0x1234567u64;
    if (observe(&low, 0xabcdef0123456789u64, 0x1234567u64) != product || low != (u32)product) {
        return 1;
    }
    u32 values[8] = {1u32, 0u32, 0xffffffffu32, 3u32, 0xf1234567u32, 33u32, 0x80000000u32, 4u32};
    u32 expected[8];
    u64 factor = 0x765432107654321u64;
    u64 carry = 0xfedcba9876543210u64;
    for (u32 i = 0; i < 8u32; ++i) {
        u128 value = (u128)values[i] * factor + carry;
        expected[i] = (u32)value;
        carry = (u32)(value >> 32u32);
    }
    if (update(values, 8u32, factor) != carry || update(values, 0u32, factor) != 0xfedcba9876543210u64) {
        return 2;
    }
    for (u32 i = 0; i < 8u32; ++i) {
        if (values[i] != expected[i]) {
            return 3;
        }
    }
    if (keep_low(&low, 0xabcdef0123456789u64, 0x1234567u64) != (product ^ (u32)product) ||
        low != (u32)product) {
        return 4;
    }
    return 0;
}
