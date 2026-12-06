// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void mark_set(in u32 word, in u32 pos, in u32 *result) {
    if (((word >> pos) & 1u32) != 0u32) *result = word;
}

[[noinline]] global void mark_clear(in i64 word, in u32 pos, in u32 *result) {
    if (((word >> pos) & 1i64) == 0i64) *result = pos;
}

[[noinline]] global u64 also_shifted(in u64 word, in u32 pos, in u32 *result) {
    const u64 shifted = word >> pos;
    if ((shifted & 1u64) != 0u64) *result = pos;
    return shifted;
}

[[abi("sysv_abi")]] global u32 check_bits() {
    u32 result = 2u32;
    for (u32 bit = 0u32; bit < 32u32; ++bit) {
        const u32 word = 1u32 << bit;
        mark_set(word, bit, &result);
        if (result != word) return 1u32;
        mark_set(~word, bit, &result);
        if (result != word) return 2u32;
    }
    for (u32 bit = 0u32; bit < 64u32; ++bit) {
        const u64 word = 1u64 << bit;
        result = 99u32;
        mark_clear((i64)word, bit, &result);
        if (result != 99u32) return 3u32;
        mark_clear((i64)~word, bit, &result);
        if (result != bit) return 4u32;
        result = 99u32;
        if (also_shifted(~0u64, bit, &result) != (~0u64 >> bit) || result != bit) return 5u32;
    }
    return 0u32;
}
