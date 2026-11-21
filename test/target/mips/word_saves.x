// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Under a base ABI that preserves the low words of the s-registers, as o32
// and x32 do, a function saves only those words: `saver`, whose planned
// callees may change every s-register, saves the ones its contract keeps
// with sw, and with sd under an ABI that preserves doublewords. Its caller
// keeps word values across it in s-registers and a doubleword value
// elsewhere, since the callee restores sign-extended low words. test_entry
// returns zero when every value survives.

volatile u32 seed = 0x1234u32;

[[noinline]] static u32 mix(in u32 a, in u32 b) { return (a ^ (b << 3)) + 0x9e37u32; }

[[noinline]] static u32 churn(in u32 a, in u32 b, in u32 c, in u32 d) {
    const u32 w = mix(a, b);
    const u32 x = mix(c, d);
    const u32 y = mix(w, x);
    return w + x + y + a + b + c + d;
}

[[noinline]] global u32 saver(in u32 a, in u32 b, in u32 c, in u32 d) {
    return churn(a, b, c, d) ^ churn(d, c, b, a);
}

global u32 test_entry() {
    const u32 s = seed;
    const u32 v0 = s + 1u32;
    const u32 v1 = s * 3u32;
    const u32 v2 = s ^ 0x80000000u32;
    const u32 v3 = s - 7u32;
    const u32 v4 = (s << 9) | 0x80000001u32;
    const u32 v5 = s + 0x7fffffffu32;
    const u64 big = ((u64)v4 << 32) | (u64)v2;
    u32 sum = 0u32;
    for (u32 i = 0u32; i < 4u32; ++i) sum = sum + saver(v0 + i, v1, v2, v3);
    if (v0 != s + 1u32 || v1 != s * 3u32 || v2 != (s ^ 0x80000000u32)) return 1u32;
    if (v3 != s - 7u32 || v4 != ((s << 9) | 0x80000001u32) || v5 != s + 0x7fffffffu32) return 2u32;
    if ((u32)(big >> 32) != v4 || (u32)big != v2) return 3u32;
    if (sum == 0u32) return 4u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
