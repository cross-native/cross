// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile i32 mark;

[[noinline]] global void label_packet(u32 word) {
    if ((word & 0x2dbu32) >= 64u32) mark = 1;
}

[[noinline]] global bool signed_nonnegative(i32 word) {
    return 63i32 >= (word & 0x2dbi32);
}

[[noinline]] global bool signed_sign_bit(i32 word) {
    return (word & (i32)0x800002dbu32) < 64i32;
}

[[noinline]] global bool irregular_boundary(u32 word) {
    return (word & 0x2dbu32) < 65u32;
}

[[noinline]] global bool runtime_mask(u32 word, u32 mask) {
    return (word & mask) >= 64u32;
}

[[noinline]] global u32 shared_mask(u32 word) {
    u32 field = word & 0x2dbu32;
    return field + ((field < 64u32) ? 5u32 : 0u32);
}

[[noinline]] global u32 threshold_edges(u64 word) {
    u32 flags = 0u32;
    if ((word & 0x8000000000000005u64) < 0x8000000000000000u64) flags |= 1u32;
    if ((word & 0x8000000000000005u64) < 1u64) flags |= 2u32;
    if ((word & 0x8000000000000005u64) >= 0u64) flags |= 4u32;
    if ((word & 0x8000000000000005u64) <= 0xffffffffffffffffu64) flags |= 8u32;
    if ((word & 0x8000000000000005u64) > 0xffffffffffffffffu64) flags |= 16u32;
    if ((word & 0x5u64) < 8u64) flags |= 32u32;
    if ((word & 0x5u64) >= 8u64) flags |= 64u32;
    return flags;
}

[[noinline]] global u32 signed_edges(i32 word) {
    u32 flags = 0u32;
    if ((word & 0x7fffffffi32) <= 2147483647i32) flags |= 1u32;
    if ((word & 0x7fffffffi32) <= -1i32) flags |= 2u32;
    if ((word & 0x7fffffffi32) > -1i32) flags |= 4u32;
    if ((word & 0x7fffffffi32) < 1i32) flags |= 8u32;
    return flags;
}

global u32 test_entry() {
    mark = 0;
    label_packet(0xfffffc3fu32);
    if (mark != 0) return 1u32;
    label_packet(0x40u32);
    if (mark != 1) return 2u32;
    if (!signed_nonnegative(-1024i32) || signed_nonnegative(64i32)) return 3u32;
    if (!signed_sign_bit((i32)0x80000040u32) || signed_sign_bit(64i32)) return 4u32;
    if (!irregular_boundary(64u32) || irregular_boundary(65u32)) return 5u32;
    if (runtime_mask(64u32, 1u32) || !runtime_mask(64u32, 64u32)) return 6u32;
    if (shared_mask(11u32) != 16u32 || shared_mask(67u32) != 67u32) return 7u32;
    if (threshold_edges(0u64) != 47u32 || threshold_edges(4u64) != 45u32 ||
        threshold_edges(0x8000000000000000u64) != 44u32) return 8u32;
    if (signed_edges(0i32) != 13u32 || signed_edges(-1i32) != 5u32) return 9u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
