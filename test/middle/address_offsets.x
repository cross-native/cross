// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Equality of addresses at constant offsets from one base, through elements,
// members, byte offsets, and negative offsets, with constant and runtime
// indices; and a constant-trip loop over a global array whose exit test
// compares pointers. test_entry returns zero when every check holds, or the
// number of the first that fails; AArch64 calls it through test_main. It
// runs with -fno-eval-calls, so that the calls run.

struct pair { u32 first; u16 second; };

global u32 words[64];
global struct pair pairs[8];

[[noinline]] static u32 opaque(in u32 value) { return value; }

[[noinline]] static u32 fill(in u32 seed) {
    u32 s = seed;
    for (u32 k = 0u32; k < 64u32; ++k) {
        s = s * 1664525u32 + 1013904223u32;
        words[k] = s;
    }
    return s;
}

global u32 test_entry() {
    u32 *base = &words[0];
    if (&words[2] != (u32 *)((u8 *)base + 8)) return 1u32;
    if (&words[3] == &words[2]) return 2u32;
    if (&words[5] - 5 != base) return 3u32;
    if (&pairs[1].second != (u16 *)((u8 *)&pairs[0] + 12)) return 4u32;
    if (&pairs[1].first == (u32 *)&pairs[0].second) return 5u32;
    if (&words[opaque(2u32)] != &words[2]) return 6u32;
    if (&words[opaque(3u32)] == &words[2]) return 7u32;
    if (fill(opaque(7u32)) != 0x8b03e047u32) return 8u32;
    u32 sum = 0u32;
    for (u32 k = 0u32; k < 64u32; ++k) sum += words[k];
    if (sum != 0xb6c91ba0u32 || words[0] != 0x3d20bdbau32) return 9u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
