// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The reference combines already evaluated booleans across a call boundary.
global volatile i32 outcome;

[[noinline]] global bool ref_all(in bool a, in bool b) { return a && b; }
[[noinline]] global bool ref_any(in bool a, in bool b) { return a || b; }
[[noinline]] global bool zero_all_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_any_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_all_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a < 0 && b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_any_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a >= 0 || b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_all_i8(in i8 a, in i8 b) {
    outcome = 0;
    if (a >= 0 && b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global i8 chain_mask_i8(in i8 a) { return ((a & (i8)0x53) & (i8)0x29) & (i8)0x16; }
[[noinline]] global i8 chain_bits_i8(in i8 a) { return ((a | (i8)0x53) | (i8)0x29) | (i8)0x16; }
[[noinline]] global i8 chain_toggle_i8(in i8 a) { return ((a ^ (i8)0x53) ^ (i8)0x29) ^ (i8)0x16; }

[[noinline]] global u32 check_i8() {
    const i8 values[5] = { 0i8, (i8)-1, (-127i8 - 1i8), 127i8, 1i8 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const i8 a = values[i];
        if (chain_mask_i8(a) != (a & (i8)0)) ++failures;
        if (chain_bits_i8(a) != (a | (i8)127)) ++failures;
        if (chain_toggle_i8(a) != (a ^ (i8)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const i8 b = values[j];
            if (zero_all_i8(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_i8(a, b) != ref_any(a != 0, b != 0)) ++failures;
            if (negative_any_i8(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (negative_all_i8(a, b) != ref_all(a < 0, b < 0)) ++failures;
            if (positive_any_i8(a, b) != ref_any(a >= 0, b >= 0)) ++failures;
            if (positive_all_i8(a, b) != ref_all(a >= 0, b >= 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_any_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_all_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a < 0 && b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_any_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a >= 0 || b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_all_i16(in i16 a, in i16 b) {
    outcome = 0;
    if (a >= 0 && b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global i16 chain_mask_i16(in i16 a) { return ((a & (i16)0x53) & (i16)0x29) & (i16)0x16; }
[[noinline]] global i16 chain_bits_i16(in i16 a) { return ((a | (i16)0x53) | (i16)0x29) | (i16)0x16; }
[[noinline]] global i16 chain_toggle_i16(in i16 a) { return ((a ^ (i16)0x53) ^ (i16)0x29) ^ (i16)0x16; }

[[noinline]] global u32 check_i16() {
    const i16 values[5] = { 0i16, (i16)-1, (-32767i16 - 1i16), 32767i16, 1i16 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const i16 a = values[i];
        if (chain_mask_i16(a) != (a & (i16)0)) ++failures;
        if (chain_bits_i16(a) != (a | (i16)127)) ++failures;
        if (chain_toggle_i16(a) != (a ^ (i16)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const i16 b = values[j];
            if (zero_all_i16(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_i16(a, b) != ref_any(a != 0, b != 0)) ++failures;
            if (negative_any_i16(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (negative_all_i16(a, b) != ref_all(a < 0, b < 0)) ++failures;
            if (positive_any_i16(a, b) != ref_any(a >= 0, b >= 0)) ++failures;
            if (positive_all_i16(a, b) != ref_all(a >= 0, b >= 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_any_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_all_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a < 0 && b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_any_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a >= 0 || b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_all_i32(in i32 a, in i32 b) {
    outcome = 0;
    if (a >= 0 && b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global i32 chain_mask_i32(in i32 a) { return ((a & (i32)0x53) & (i32)0x29) & (i32)0x16; }
[[noinline]] global i32 chain_bits_i32(in i32 a) { return ((a | (i32)0x53) | (i32)0x29) | (i32)0x16; }
[[noinline]] global i32 chain_toggle_i32(in i32 a) { return ((a ^ (i32)0x53) ^ (i32)0x29) ^ (i32)0x16; }

[[noinline]] global u32 check_i32() {
    const i32 values[5] = { 0i32, (i32)-1, (-2147483647i32 - 1i32), 2147483647i32, 1i32 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const i32 a = values[i];
        if (chain_mask_i32(a) != (a & (i32)0)) ++failures;
        if (chain_bits_i32(a) != (a | (i32)127)) ++failures;
        if (chain_toggle_i32(a) != (a ^ (i32)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const i32 b = values[j];
            if (zero_all_i32(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_i32(a, b) != ref_any(a != 0, b != 0)) ++failures;
            if (negative_any_i32(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (negative_all_i32(a, b) != ref_all(a < 0, b < 0)) ++failures;
            if (positive_any_i32(a, b) != ref_any(a >= 0, b >= 0)) ++failures;
            if (positive_all_i32(a, b) != ref_all(a >= 0, b >= 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_any_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_all_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a < 0 && b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_any_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a >= 0 || b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_all_i64(in i64 a, in i64 b) {
    outcome = 0;
    if (a >= 0 && b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global i64 chain_mask_i64(in i64 a) { return ((a & (i64)0x53) & (i64)0x29) & (i64)0x16; }
[[noinline]] global i64 chain_bits_i64(in i64 a) { return ((a | (i64)0x53) | (i64)0x29) | (i64)0x16; }
[[noinline]] global i64 chain_toggle_i64(in i64 a) { return ((a ^ (i64)0x53) ^ (i64)0x29) ^ (i64)0x16; }

[[noinline]] global u32 check_i64() {
    const i64 values[5] = { 0i64, (i64)-1, (-9223372036854775807i64 - 1i64), 9223372036854775807i64, 1i64 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const i64 a = values[i];
        if (chain_mask_i64(a) != (a & (i64)0)) ++failures;
        if (chain_bits_i64(a) != (a | (i64)127)) ++failures;
        if (chain_toggle_i64(a) != (a ^ (i64)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const i64 b = values[j];
            if (zero_all_i64(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_i64(a, b) != ref_any(a != 0, b != 0)) ++failures;
            if (negative_any_i64(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (negative_all_i64(a, b) != ref_all(a < 0, b < 0)) ++failures;
            if (positive_any_i64(a, b) != ref_any(a >= 0, b >= 0)) ++failures;
            if (positive_all_i64(a, b) != ref_all(a >= 0, b >= 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_any_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool negative_all_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a < 0 && b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_any_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a >= 0 || b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool positive_all_i128(in i128 a, in i128 b) {
    outcome = 0;
    if (a >= 0 && b >= 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global i128 chain_mask_i128(in i128 a) { return ((a & (i128)0x53) & (i128)0x29) & (i128)0x16; }
[[noinline]] global i128 chain_bits_i128(in i128 a) { return ((a | (i128)0x53) | (i128)0x29) | (i128)0x16; }
[[noinline]] global i128 chain_toggle_i128(in i128 a) { return ((a ^ (i128)0x53) ^ (i128)0x29) ^ (i128)0x16; }

[[noinline]] global u32 check_i128() {
    const i128 values[5] = { 0i128, (i128)-1, (-170141183460469231731687303715884105727i128 - 1i128), 170141183460469231731687303715884105727i128, 1i128 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const i128 a = values[i];
        if (chain_mask_i128(a) != (a & (i128)0)) ++failures;
        if (chain_bits_i128(a) != (a | (i128)127)) ++failures;
        if (chain_toggle_i128(a) != (a ^ (i128)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const i128 b = values[j];
            if (zero_all_i128(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_i128(a, b) != ref_any(a != 0, b != 0)) ++failures;
            if (negative_any_i128(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (negative_all_i128(a, b) != ref_all(a < 0, b < 0)) ++failures;
            if (positive_any_i128(a, b) != ref_any(a >= 0, b >= 0)) ++failures;
            if (positive_all_i128(a, b) != ref_all(a >= 0, b >= 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_u8(in u8 a, in u8 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_u8(in u8 a, in u8 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u8 chain_mask_u8(in u8 a) { return ((a & (u8)0x53) & (u8)0x29) & (u8)0x16; }
[[noinline]] global u8 chain_bits_u8(in u8 a) { return ((a | (u8)0x53) | (u8)0x29) | (u8)0x16; }
[[noinline]] global u8 chain_toggle_u8(in u8 a) { return ((a ^ (u8)0x53) ^ (u8)0x29) ^ (u8)0x16; }

[[noinline]] global u32 check_u8() {
    const u8 values[5] = { 0u8, (u8)-1, 128u8, 255u8, 1u8 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u8 a = values[i];
        if (chain_mask_u8(a) != (a & (u8)0)) ++failures;
        if (chain_bits_u8(a) != (a | (u8)127)) ++failures;
        if (chain_toggle_u8(a) != (a ^ (u8)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const u8 b = values[j];
            if (zero_all_u8(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_u8(a, b) != ref_any(a != 0, b != 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_u16(in u16 a, in u16 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_u16(in u16 a, in u16 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u16 chain_mask_u16(in u16 a) { return ((a & (u16)0x53) & (u16)0x29) & (u16)0x16; }
[[noinline]] global u16 chain_bits_u16(in u16 a) { return ((a | (u16)0x53) | (u16)0x29) | (u16)0x16; }
[[noinline]] global u16 chain_toggle_u16(in u16 a) { return ((a ^ (u16)0x53) ^ (u16)0x29) ^ (u16)0x16; }

[[noinline]] global u32 check_u16() {
    const u16 values[5] = { 0u16, (u16)-1, 32768u16, 65535u16, 1u16 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u16 a = values[i];
        if (chain_mask_u16(a) != (a & (u16)0)) ++failures;
        if (chain_bits_u16(a) != (a | (u16)127)) ++failures;
        if (chain_toggle_u16(a) != (a ^ (u16)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const u16 b = values[j];
            if (zero_all_u16(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_u16(a, b) != ref_any(a != 0, b != 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_u32(in u32 a, in u32 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_u32(in u32 a, in u32 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u32 chain_mask_u32(in u32 a) { return ((a & (u32)0x53) & (u32)0x29) & (u32)0x16; }
[[noinline]] global u32 chain_bits_u32(in u32 a) { return ((a | (u32)0x53) | (u32)0x29) | (u32)0x16; }
[[noinline]] global u32 chain_toggle_u32(in u32 a) { return ((a ^ (u32)0x53) ^ (u32)0x29) ^ (u32)0x16; }

[[noinline]] global u32 check_u32() {
    const u32 values[5] = { 0u32, (u32)-1, 2147483648u32, 4294967295u32, 1u32 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u32 a = values[i];
        if (chain_mask_u32(a) != (a & (u32)0)) ++failures;
        if (chain_bits_u32(a) != (a | (u32)127)) ++failures;
        if (chain_toggle_u32(a) != (a ^ (u32)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const u32 b = values[j];
            if (zero_all_u32(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_u32(a, b) != ref_any(a != 0, b != 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_u64(in u64 a, in u64 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_u64(in u64 a, in u64 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u64 chain_mask_u64(in u64 a) { return ((a & (u64)0x53) & (u64)0x29) & (u64)0x16; }
[[noinline]] global u64 chain_bits_u64(in u64 a) { return ((a | (u64)0x53) | (u64)0x29) | (u64)0x16; }
[[noinline]] global u64 chain_toggle_u64(in u64 a) { return ((a ^ (u64)0x53) ^ (u64)0x29) ^ (u64)0x16; }

[[noinline]] global u32 check_u64() {
    const u64 values[5] = { 0u64, (u64)-1, 9223372036854775808u64, 18446744073709551615u64, 1u64 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u64 a = values[i];
        if (chain_mask_u64(a) != (a & (u64)0)) ++failures;
        if (chain_bits_u64(a) != (a | (u64)127)) ++failures;
        if (chain_toggle_u64(a) != (a ^ (u64)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const u64 b = values[j];
            if (zero_all_u64(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_u64(a, b) != ref_any(a != 0, b != 0)) ++failures;
        }
    }
    return failures;
}
[[noinline]] global bool zero_all_u128(in u128 a, in u128 b) {
    outcome = 0;
    if (a == 0 && b == 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool nonzero_any_u128(in u128 a, in u128 b) {
    outcome = 0;
    if (a != 0 || b != 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u128 chain_mask_u128(in u128 a) { return ((a & (u128)0x53) & (u128)0x29) & (u128)0x16; }
[[noinline]] global u128 chain_bits_u128(in u128 a) { return ((a | (u128)0x53) | (u128)0x29) | (u128)0x16; }
[[noinline]] global u128 chain_toggle_u128(in u128 a) { return ((a ^ (u128)0x53) ^ (u128)0x29) ^ (u128)0x16; }

[[noinline]] global u32 check_u128() {
    const u128 values[5] = { 0u128, (u128)-1, 170141183460469231731687303715884105728u128, 340282366920938463463374607431768211455u128, 1u128 };
    u32 failures = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u128 a = values[i];
        if (chain_mask_u128(a) != (a & (u128)0)) ++failures;
        if (chain_bits_u128(a) != (a | (u128)127)) ++failures;
        if (chain_toggle_u128(a) != (a ^ (u128)108)) ++failures;
        for (u32 j = 0; j < 5; ++j) {
            const u128 b = values[j];
            if (zero_all_u128(a, b) != ref_all(a == 0, b == 0)) ++failures;
            if (nonzero_any_u128(a, b) != ref_any(a != 0, b != 0)) ++failures;
        }
    }
    return failures;
}

[[noinline]] global bool mixed_sign(in i32 a, in i64 b) {
    outcome = 0;
    if (a < 0i32 || b < 0i64) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool mixed_zero(in u32 a, in u64 b) {
    outcome = 0;
    if (a == 0u32 && b == 0u64) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool guarded_pointer(in i32 a, in i32 *p) { return a < 0 || *p < 0; }
[[noinline]] global bool guarded_division(in i32 a, in i32 d) { return a < 0 || 11 / d < 0; }
global volatile i32 observations;
[[noinline]] global i32 observe() { ++observations; return -1; }
[[noinline]] global bool guarded_call(in i32 a) { return a < 0 || observe() < 0; }
[[noinline]] global bool guarded_volatile(in i32 a) { return a < 0 || observations < 0; }
// Constants commute, but a shared intermediate keeps its original mask.
[[noinline]] global u32 shared_mask(in u32 a) {
    const u32 first = 0xffu32 & a;
    return (0x35u32 & first) ^ first;
}
// A dereferenceable second load is legal to speculate, within the budget.
global i32 samples[2];
[[noinline]] global bool loaded_sign() {
    const i32 a = samples[0], b = samples[1];
    outcome = 0;
    if (a < 0 || b < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool costly_sign(in i32 a, in i32 b, in i32 c) {
    outcome = 0;
    if (a < 0 || ((b * c + b) ^ c) < 0) outcome = 1;
    return outcome != 0;
}
// These second operands may execute speculatively, within the budget.
global i32 second_sign;
[[noinline]] global bool speculated_load(in i32 a) {
    outcome = 0;
    if (a < 0 || second_sign < 0) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool speculated_bits(in i32 a, in i32 b) {
    outcome = 0;
    if (a < 0 || (b ^ 1) < 0) outcome = 1;
    return outcome != 0;
}
// Reversing operands preserves the same sign/zero identities.
[[noinline]] global bool mirrored_sign(in i32 a, in i32 b) {
    outcome = 0;
    if (0 > a || 0 > b) outcome = 1;
    return outcome != 0;
}
// Reproducer for three updates of the same flags, with our own names.
struct Flags { u32 bits; };
[[noinline]] global void clear_flags(in struct Flags *p) {
    p->bits &= ~1u32;
    p->bits &= ~2u32;
    p->bits &= ~16u32;
}
// Independent pair filtering loop: both values are evaluated before testing.
[[noinline]] global i32 sum_nonnegative(in i32 *left, in i32 *right, in u32 size) {
    i32 total = 0;
    for (u32 i = 0; i < size; ++i) {
        const i32 a = left[i], b = right[i];
        if (a < 0 || b < 0) continue;
        total += a + b;
    }
    return total;
}
// Common-value masks must fold before branch-combining profitability.
[[noinline]] global bool selected_flags(in u32 bits) {
    outcome = 0;
    if ((bits & 0x8000u32) || (bits & 0x4000u32) || (bits & 16u32)) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool selected_value(in u32 bits) {
    return (bits & 0x8000u32) != 0u32 || (bits & 16u32) != 0u32;
}
[[noinline]] global bool absent_flags(in u32 bits) {
    outcome = 0;
    if ((bits & 0x8000u32) == 0u32 && (bits & 16u32) == 0u32) outcome = 1;
    return outcome != 0;
}
[[noinline]] global bool separate_flags(in u32 a, in u32 b) {
    outcome = 0;
    if ((a & 0x8000u32) || (b & 16u32)) outcome = 1;
    return outcome != 0;
}
[[noinline]] global u8 mask_union_u8(in u8 x) {
    return (x & 0x55u8) | (0xaau8 & x);
}
[[noinline]] global u8 mask_intersection_u8(in u8 x) {
    return (0xfeu8 | x) & (x | 0xfdu8);
}
[[noinline]] global u8 mask_shared_u8(in u8 x) {
    const u8 first = x & 0x55u8;
    const u8 second = x & 0xaau8;
    const u8 combined = first | second;
    return (combined + first) ^ second;
}
[[noinline]] global u16 mask_union_u16(in u16 x) {
    return (x & 0x5555u16) | (0xaaaau16 & x);
}
[[noinline]] global u16 mask_intersection_u16(in u16 x) {
    return (0xfffeu16 | x) & (x | 0xfffdu16);
}
[[noinline]] global u16 mask_shared_u16(in u16 x) {
    const u16 first = x & 0x5555u16;
    const u16 second = x & 0xaaaau16;
    const u16 combined = first | second;
    return (combined + first) ^ second;
}
[[noinline]] global u32 mask_union_u32(in u32 x) {
    return (x & 0x55555555u32) | (0xaaaaaaaau32 & x);
}
[[noinline]] global u32 mask_intersection_u32(in u32 x) {
    return (0xfffffffeu32 | x) & (x | 0xfffffffdu32);
}
[[noinline]] global u32 mask_shared_u32(in u32 x) {
    const u32 first = x & 0x55555555u32;
    const u32 second = x & 0xaaaaaaaau32;
    const u32 combined = first | second;
    return (combined + first) ^ second;
}
[[noinline]] global u64 mask_union_u64(in u64 x) {
    return (x & 0x5555555555555555u64) | (0xaaaaaaaaaaaaaaaau64 & x);
}
[[noinline]] global u64 mask_intersection_u64(in u64 x) {
    return (0xfffffffffffffffeu64 | x) & (x | 0xfffffffffffffffdu64);
}
[[noinline]] global u64 mask_shared_u64(in u64 x) {
    const u64 first = x & 0x5555555555555555u64;
    const u64 second = x & 0xaaaaaaaaaaaaaaaau64;
    const u64 combined = first | second;
    return (combined + first) ^ second;
}
[[noinline]] global u128 mask_union_u128(in u128 x) {
    return (x & 0x55555555555555555555555555555555u128) | (0xaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaau128 & x);
}
[[noinline]] global u128 mask_intersection_u128(in u128 x) {
    return (0xfffffffffffffffffffffffffffffffeu128 | x) & (x | 0xfffffffffffffffffffffffffffffffdu128);
}
[[noinline]] global u128 mask_shared_u128(in u128 x) {
    const u128 first = x & 0x55555555555555555555555555555555u128;
    const u128 second = x & 0xaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaau128;
    const u128 combined = first | second;
    return (combined + first) ^ second;
}
global u32 test_entry() {
    u32 failures = 0;
    for (u32 choice = 0; choice < 8; ++choice) {
        const u32 flags = ((choice & 1u32) << 15) | ((choice & 2u32) << 13) |
                          ((choice & 4u32) << 2) | 0x201u32;
        if (selected_flags(flags) != (choice != 0u32)) ++failures;
        if (selected_value(flags) != ((flags & 0x8010u32) != 0u32)) ++failures;
        if (absent_flags(flags) != ((flags & 0x8010u32) == 0u32)) ++failures;
        if (separate_flags(flags, flags) != ((flags & 0x8010u32) != 0u32)) ++failures;
    }
    u8 masks_u8[7] = { 0x0u8, 0x1u8, 0x80u8, 0x7fu8, 0xffu8, 0x55u8, 0xaau8 };
    for (u32 i = 0; i < 7; ++i) {
        const u8 x = masks_u8[i];
        if (mask_union_u8(x) != x) ++failures;
        if (mask_intersection_u8(x) != (x | 0xfcu8)) ++failures;
        if (mask_shared_u8(x) != (u8)((x + (x & 0x55u8)) ^ (x & 0xaau8))) ++failures;
    }
    u16 masks_u16[7] = { 0x0u16, 0x1u16, 0x8000u16, 0x7fffu16, 0xffffu16, 0x5555u16, 0xaaaau16 };
    for (u32 i = 0; i < 7; ++i) {
        const u16 x = masks_u16[i];
        if (mask_union_u16(x) != x) ++failures;
        if (mask_intersection_u16(x) != (x | 0xfffcu16)) ++failures;
        if (mask_shared_u16(x) != (u16)((x + (x & 0x5555u16)) ^ (x & 0xaaaau16))) ++failures;
    }
    u32 masks_u32[7] = { 0x0u32, 0x1u32, 0x80000000u32, 0x7fffffffu32, 0xffffffffu32, 0x55555555u32, 0xaaaaaaaau32 };
    for (u32 i = 0; i < 7; ++i) {
        const u32 x = masks_u32[i];
        if (mask_union_u32(x) != x) ++failures;
        if (mask_intersection_u32(x) != (x | 0xfffffffcu32)) ++failures;
        if (mask_shared_u32(x) != (u32)((x + (x & 0x55555555u32)) ^ (x & 0xaaaaaaaau32))) ++failures;
    }
    u64 masks_u64[7] = { 0x0u64, 0x1u64, 0x8000000000000000u64, 0x7fffffffffffffffu64, 0xffffffffffffffffu64, 0x5555555555555555u64, 0xaaaaaaaaaaaaaaaau64 };
    for (u32 i = 0; i < 7; ++i) {
        const u64 x = masks_u64[i];
        if (mask_union_u64(x) != x) ++failures;
        if (mask_intersection_u64(x) != (x | 0xfffffffffffffffcu64)) ++failures;
        if (mask_shared_u64(x) != (u64)((x + (x & 0x5555555555555555u64)) ^ (x & 0xaaaaaaaaaaaaaaaau64))) ++failures;
    }
    u128 masks_u128[7] = { 0x0u128, 0x1u128, 0x80000000000000000000000000000000u128, 0x7fffffffffffffffffffffffffffffffu128, 0xffffffffffffffffffffffffffffffffu128, 0x55555555555555555555555555555555u128, 0xaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaau128 };
    for (u32 i = 0; i < 7; ++i) {
        const u128 x = masks_u128[i];
        if (mask_union_u128(x) != x) ++failures;
        if (mask_intersection_u128(x) != (x | 0xfffffffffffffffffffffffffffffffcu128)) ++failures;
        if (mask_shared_u128(x) != (u128)((x + (x & 0x55555555555555555555555555555555u128)) ^ (x & 0xaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaau128))) ++failures;
    }
    failures += check_i8();
    failures += check_i16();
    failures += check_i32();
    failures += check_i64();
    failures += check_i128();
    failures += check_u8();
    failures += check_u16();
    failures += check_u32();
    failures += check_u64();
    failures += check_u128();
    if (!guarded_pointer(-1, (i32 *)0)) ++failures;
    if (!guarded_division(-1, 0)) ++failures;
    observations = 0;
    if (!guarded_call(-1) || observations != 0) ++failures;
    if (!guarded_call(0) || observations != 1) ++failures;
    observations = -1;
    if (!guarded_volatile(0) || !guarded_volatile(-1)) ++failures;
    for (i32 a = -2; a <= 2; ++a) {
        for (i32 b = -2; b <= 2; ++b) {
            if (mixed_sign(a, (i64)b) != ref_any(a < 0, b < 0)) ++failures;
            if (mixed_zero((u32)a, (u64)b) != ref_all(a == 0, b == 0)) ++failures;
            second_sign = b;
            if (speculated_load(a) != ref_any(a < 0, b < 0)) ++failures;
            if (speculated_bits(a, b) != ref_any(a < 0, b < 0)) ++failures;
            if (mirrored_sign(a, b) != ref_any(a < 0, b < 0)) ++failures;
            samples[0] = a;
            samples[1] = b;
            if (loaded_sign() != ref_any(a < 0, b < 0)) ++failures;
        }
        if (shared_mask((u32)a) != (((u32)a & 0x35u32) ^ ((u32)a & 0xffu32))) ++failures;
    }
    i32 left[5] = { 3, -1, 0, 5, -4 };
    i32 right[5] = { 4, 3, -7, 6, -3 };
    if (sum_nonnegative(left, right, 5) != 18) ++failures;
    if (sum_nonnegative((i32 *)0, (i32 *)0, 0) != 0) ++failures;
    struct Flags flags;
    flags.bits = 0xffffffffu32;
    clear_flags(&flags);
    if (flags.bits != 0xffffffecu32) ++failures;
    return failures;
}

global u32 test_main() { return test_entry(); }
