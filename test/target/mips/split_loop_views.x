// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u16 observed;

[[noinline, runtime_only, weak, clobber("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7")]]
global u32 adjust(u32 x) { return x * 3u32 + 5u32; }

[[noinline, runtime_only]]
global u32 tally(u16 key, u32 offset, u32 rounds) {
    u32 total = 0u32;
    do {
        u32 count = 12u32;
        do {
            if (count < (u32)key) {
                if (total < count) total += count;
                else total += 2u32;
            } else total += 1u32;
        } while (--count);
        if (total & 1u32) total += adjust((u32)key + offset);
    } while (--rounds);
    observed = key;
    return total;
}

global i32 test_entry() {
    if (tally(2u16, 13u32, 4u32) != 152u32 || observed != 2u16) return 1;
    if (tally(6u16, 0u32, 3u32) != 120u32 || observed != 6u16) return 2;
    if (tally(50000u16, 17u32, 5u32) != 130u32 || observed != 50000u16) return 3;
    return 0;
}
