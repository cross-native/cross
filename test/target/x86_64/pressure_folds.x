// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void smaller(in u64 a, in u64 b, in u64 *dst) {
    if (a < b) *dst = a;
}

[[noinline]] global void equal(in u64 a, in u64 *dst) {
    if (a == 1712u64) *dst = a;
}

[[noinline]] global void masked(in u64 a, in u64 *dst) {
    if ((a & 16u64) != 0u64) *dst = a;
}

[[noinline]] global u64 lower(in u64 a, in u64 b) {
    return a < b ? a : b;
}

[[noinline]] global i32 higher(in i32 a, in i32 b) {
    return a < b ? b : a;
}

global u32 test_entry() {
    u64 result = 7u64;
    smaller(3u64, 2u64, &result);
    if (result != 7u64) return 1u32;
    smaller(9u64, 0x8000000000000000u64, &result);
    if (result != 9u64) return 2u32;
    equal(1713u64, &result);
    if (result != 9u64) return 3u32;
    equal(1712u64, &result);
    if (result != 1712u64) return 4u32;
    masked(0x100000000u64, &result);
    if (result != 1712u64) return 5u32;
    masked(0x100000010u64, &result);
    if (result != 0x100000010u64) return 6u32;
    if (lower(7u64, 0x8000000000000000u64) != 7u64 ||
        lower(17u64, 9u64) != 9u64) return 7u32;
    if (higher(-7, 3) != 3 || higher(11, -9) != 11 || higher(7, 7) != 7) return 8u32;
    return 0u32;
}
