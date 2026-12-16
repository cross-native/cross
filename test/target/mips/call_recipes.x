// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// With fp reserved, both the address and the mask have to span two
// clobbering calls in the same block. Each is also read between calls.
global u32 words[8];

[[noinline, weak, runtime_only, clobber("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7")]]
global u32 fold(in u32 *p, in u32 k) {
    const u32 i = k & 7u32;
    p[i] += k;
    return p[i];
}

[[noinline, runtime_only]]
global u32 rounds(in u32 n) {
    u32 k = n;
    for (u32 r = 0u32; r < n; ++r) {
        k += fold(words, k ^ 0x12345678u32);
        k ^= words[k & 7u32] + 0x12345678u32;
        k += fold(words, k - 0x12345678u32);
        k += words[(k >> 3) & 7u32] ^ 0x12345678u32;
    }
    return k;
}

// Only the taken arm needs the address and constant after the call.
[[noinline, runtime_only]]
global u32 arm(in u32 n) {
    u32 k = n ^ 0x12345678u32;
    k += words[k & 7u32] ^ 0x12345678u32;
    k = fold(words, k);
    if (k & 1u32) {
        k ^= words[k & 7u32] + 0x12345678u32;
        return (k + words[n & 7u32]) ^ 0x12345678u32;
    }
    return k;
}

// The second call needs the address, but splits the constant again
// before any use. Only the last restore of the constant should survive.
[[noinline, runtime_only]]
global u32 late(in u32 n) {
    u32 k = n ^ 0x12345678u32;
    k += words[k & 7u32] ^ 0x12345678u32;
    if (n & 1u32) {
        if (n & 2u32) k = fold(words, k);
        k = fold(words, k);
        k ^= words[k & 7u32] + 0x12345678u32;
        return (k + words[n & 7u32]) ^ 0x12345678u32;
    }
    return k;
}

global i32 test_entry() {
    if (rounds(0u32) != 0u32) return 1;
    if (rounds(1u32) != 0xedcba98du32) return 2;
    if (rounds(13u32) != 0x309da0ebu32) return 3;
    if (arm(5u32) != 0xa87d2c8eu32) return 4;
    if (arm(5u32) != 0xf50454f9u32) return 5;
    if (late(1u32) != 0xb533921bu32) return 6;
    if (late(3u32) != 0x42c41951u32) return 7;
    return 0;
}
