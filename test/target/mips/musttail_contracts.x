// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Mandatory tail calls between private functions and fixed interfaces.
// test_entry returns zero when every result matches.

global volatile u32 hits;

[[noinline]] global u32 mix(u32 x) { return x * 2654435761u32; }
global u32 (*volatile mixer)(u32) = mix;

// Keeps values across opaque calls in saved registers, which a 32-bit ABI
// on a 64-bit CPU saves and restores as words.
[[noinline]] global void count_hit() {
    const u32 a = hits;
    const u32 b = mixer(a);
    const u32 c = mixer(b);
    hits = a + 1u32 + (b - mix(a)) + (c - mix(b));
}

// A private function whose mandatory tail callee keeps less than the
// private transport would: its callers keep their wide values themselves.
[[noinline]] static void maybe_hit(u32 n) {
    if (n >= 8192u32) {
        [[musttail]] return count_hit();
    }
}

global u64 keep_across(u64 value, u32 n) {
    const u64 kept = value * 3u64;
    maybe_hit(n);
    return kept + 1u64;
}

// A fixed interface jumps to a private leaf, which needs no more stack
// alignment than the caller's ABI gives.
[[noinline]] static u32 leaf_sum(u32 a, u32 b) { return a + b; }

global u32 sum_or_zero(u32 a, u32 b) {
    if (a != 0u32) {
        [[musttail]] return leaf_sum(a, b);
    }
    return 0u32;
}

// The private bank uses s0 for word 15. A jump cannot swap a0
// and s0 and also preserve s0 for the original caller.
[[noinline]] static u32 ends(u32 a, u32 b, u32 c, u32 d, u32 e,
                             u32 f, u32 g, u32 h, u32 i, u32 j,
                             u32 k, u32 l, u32 m, u32 n, u32 o) {
    return a + 3 * o;
}

[[noinline]] static u32 swap_ends(u32 a, u32 b, u32 c, u32 d, u32 e,
                                  u32 f, u32 g, u32 h, u32 i, u32 j,
                                  u32 k, u32 l, u32 m, u32 n, u32 o) {
    [[musttail]] return ends(o, b, c, d, e, f, g, h, i, j, k, l, m, n, a);
}

global u32 test_entry() {
    if (keep_across(0x100000002u64, 9000u32) != 0x300000007u64 || hits != 1u32) return 1u32;
    if (keep_across(5u64, 1u32) != 16u64 || hits != 1u32) return 2u32;
    if (sum_or_zero(2u32, 3u32) != 5u32 || sum_or_zero(0u32, 3u32) != 0u32) return 3u32;
    if (swap_ends(hits, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, hits + 14) != 18) return 4;
    return 0u32;
}
