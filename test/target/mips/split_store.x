// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The profile starts inside the loop. The unprofiled guard favors its
// nonreturning edge. Only the conditional call needs to save newest.
global volatile u32 stopped;
global volatile u32 samples[16];

[[noinline, runtime_only, weak]]
global u32 step(in u32 x) { return x * 3u32 + 7u32; }

[[noinline, runtime_only]]
global u32 scan(in u32 count, in u32 salt) {
    const u32 a = samples[0], b = samples[1], c = samples[2];
    const u32 d = samples[3], e = samples[4], f = samples[5];
    const u32 g = samples[6], h = samples[7], i = samples[8];
    const u32 mask = 0x5f13579bu32, bias_mask = 0x74120efau32;
    const u32 bias = samples[9] * salt;
    if ($::expect(stopped != 0u32, 1)) for (;;) {}
    u32 sum = salt;
    for (u32 k = 0u32; k < count; ++k) {
        u32 changing = sum ^ k;
        sum = step(changing + a);
        if (sum & 1u32) sum = step(sum ^ mask);
        sum += (sum ^ b) + (sum & c) + (sum | d);
        sum = step(sum ^ bias);
        const u32 newest = sum ^ samples[k & 15u32];
        if (sum & 2u32) sum = step(sum ^ changing);
        sum += newest ^ bias_mask;
        sum += (sum ^ e) + (sum & f) + (sum | g) + (sum ^ h) + (sum & i);
        sum ^= mask;
    }
    return sum;
}

// This value crosses one call block. Its definition's block can be
// directly sampled or inferred from the same partial window.
[[noinline, runtime_only]]
global u32 single(in u32 count, in u32 salt) {
    if (stopped & 2u32) return salt;
    const u32 a = samples[0], b = samples[1], c = samples[2];
    const u32 d = samples[3], e = samples[4], f = samples[5];
    const u32 g = samples[6], h = samples[7], i = samples[8];
    const u32 bias = samples[9] * salt;
    if ($::expect(stopped != 0u32, 1)) for (;;) {}
    for (u32 j = 0u32; j < count; ++j) {
        salt = step(salt + a) + (b ^ c) + (d | salt) + (e & salt);
        salt += (f ^ salt) + (g & salt) + (h | salt) + (i ^ salt);
        salt ^= bias;
    }
    return salt;
}

global i32 test_entry() {
    for (u32 j = 0u32; j < 16u32; ++j) samples[j] = 13u32 * j + 5u32;
    if (scan(0u32, 43u32) != 43u32) return 1;
    if (scan(7u32, 43u32) != 0xa98e6a55u32) return 2;
    if (scan(19u32, 43u32) != 0xf2fbe495u32) return 3;
    return single(7u32, 43u32) != 0x4ccccd6du32;
}
