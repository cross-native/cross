// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 keep(in u32 input, in u32 count) {
    return input & ((1u32 << count) - 1u32);
}

[[noinline, runtime_only]]
global u64 set_low(in u64 input, in u32 count) {
    return ((1u64 << count) - 1u64) | input;
}

[[noinline, runtime_only]]
global u64 flip(in u64 input, in u32 count) {
    return input ^ ((1u64 << count) - 1u64);
}

[[noinline, runtime_only]]
global u32 share(in u32 input, in u32 count) {
    u32 bit = 1u32 << count;
    return (input & (bit - 1u32)) + bit;
}

global u32 test_main() {
    u64 word = 0xa5c6846784014567u64;
    u64 mask = 0u64;
    for (u32 n = 0u32; n < 64u32; n++) {
        if (set_low(word, n) != (word | mask)) return 1;
        if (flip(word, n) != (word ^ mask)) return 2;
        if (n < 32u32) {
            u32 low = (u32)(word & mask);
            if (keep((u32)word, n) != low) return 3;
            if (share((u32)word, n) != low + (u32)mask + 1u32) return 4;
        }
        mask = mask * 2u64 + 1u64;
    }
    return 0;
}
