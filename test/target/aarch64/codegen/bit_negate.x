// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union float_bits {
    f32 value;
    u32 bits;
};

[[noinline, runtime_only]] global f32 signed_bit(in u32 mode, in f32 x) {
    f32 value = x;
    if ((mode & 128u32) != 0u32) value = -value;
    return value * 2.0f32;
}

[[noinline, runtime_only]] global f32 signed_mask(in u32 mode, in f32 x) {
    f32 value = x;
    if ((mode & 192u32) != 0u32) value = -value;
    return value * 2.0f32;
}

global u32 test_main() {
    union float_bits result;
    result.value = signed_bit(128u32, 0.0f32);
    if (result.bits != 0x80000000u32) return 1u32;
    result.value = signed_bit(64u32, 0.0f32);
    if (result.bits != 0u32) return 2u32;
    if (signed_bit(128u32, -3.5f32) != 7.0f32) return 3u32;
    if (signed_bit(0u32, -3.5f32) != -7.0f32) return 4u32;
    if (signed_mask(64u32, 3.5f32) != -7.0f32) return 5u32;
    return 0u32;
}
