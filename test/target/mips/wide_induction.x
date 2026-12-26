// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The header evaluates the addition even on the final, failing test.
[[noinline]] global u32 header_view(u32 n) {
    u32 i = 0;
    volatile u64 value = 0;
    for (;;) {
        value = (u64)(i + 0x80000000u32);
        if (i < (n & 0x80000000u32)) i += 0x80000000u32;
        else break;
    }
    return (u32)(value >> 32);
}

// The less-than edge exits. The other edge can carry a wrapping step.
[[noinline]] global u32 reverse_view(u32 n) {
    u32 i = 0;
    u32 count = 0;
    volatile u64 value = 0;
    for (;;) {
        if (i < (n & 0x80000000u32)) break;
        value = (u64)i;
        if (++count == 3) break;
        i += 0x80000000u32;
    }
    return (u32)(value >> 32);
}

// Both arms reach the update. Neither establishes the bound there.
[[noinline]] global u32 both_continue(u32 n) {
    u32 i = 0;
    u32 count = 0;
    volatile u64 value = 0;
    for (;;) {
        if (i < (n & 0x80000000u32)) value = 7;
        else value = (u64)i;
        if (++count == 3) break;
        i += 0x80000000u32;
    }
    return (u32)(value >> 32);
}

global i32 test_entry() {
    if (header_view(0x80000000u32)) return 1;
    if (reverse_view(0)) return 2;
    if (both_continue(0)) return 3;
    return 0;
}
