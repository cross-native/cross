// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 scan(in const u8 *data, in u32 start, in u32 count, in u32 end) {
    u32 used = 0;
    u32 sum = 0;
    while (used < count && start + used < end) {
        u32 byte = data[start + used];
        if (byte == 255u32) {
            break;
        }
        sum = sum * 31u32 + byte;
        ++used;
    }
    return sum ^ used;
}

[[noinline]] global u32 reference_scan(in const u8 *data, in u32 start, in u32 count, in u32 end) {
    u32 used = 0;
    u32 sum = 0;
    while (used < count) {
        if (start + used >= end) {
            return sum ^ used;
        }
        u32 byte = data[start + used];
        if (byte == 255u32) {
            return sum ^ used;
        }
        sum = sum * 31u32 + byte;
        ++used;
    }
    return sum ^ used;
}

[[noinline]] global u32 carry_words(in u32 factor, in const u32 *right, in u32 *result) {
    u32 carry = 0;
    for (u32 i = 0; i < 24u32; ++i) {
        u64 sum = (u64)factor * right[i] + result[i] + carry;
        result[i] = (u32)sum;
        carry = (u32)(sum >> 32u32);
    }
    return carry;
}

[[abi("sysv_abi")]] global i32 test_entry() {
    u8 data[8] = {11u8, 17u8, 23u8, 29u8, 255u8, 37u8, 41u8, 43u8};
    for (u32 start = 0; start <= 8u32; ++start) {
        for (u32 count = 0; count <= 9u32; ++count) {
            for (u32 end = 0; end <= 8u32; ++end) {
                if (scan(data, start, count, end) != reference_scan(data, start, count, end)) {
                    return 1;
                }
            }
        }
    }
    u32 right[24];
    u32 actual[24];
    u32 expected[24];
    u32 state = 1234567u32;
    for (u32 trial = 0; trial < 7u32; ++trial) {
        u32 factor = trial == 0u32 ? 0u32 : state;
        for (u32 i = 0; i < 24u32; ++i) {
            state = state * 1103515245u32 + 12345u32;
            right[i] = state;
            state = state * 1103515245u32 + 12345u32;
            actual[i] = state;
            expected[i] = state;
        }
        u32 carry = carry_words(factor, right, actual);
        u32 reference_carry = 0;
        for (u32 i = 0; i < 24u32; ++i) {
            u64 product = (u64)factor * right[i];
            u64 low = (u32)product + (u64)expected[i] + reference_carry;
            expected[i] = (u32)low;
            reference_carry = (u32)(product >> 32u32) + (u32)(low >> 32u32);
            if (expected[i] != actual[i]) {
                return 2;
            }
        }
        if (carry != reference_carry) {
            return 3;
        }
    }
    return 0;
}
