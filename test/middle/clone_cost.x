// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Passing a nonzero mode saves the entry test, never the other arm.
[[noinline, link_name("scrub")]]
static u32 scrub(in u32 x, in u32 mode) {
    if (mode == 0u32) {
        for (u32 i = 0; i < 23u32; ++i)
            x = (x ^ (x >> 5u32)) * 71u32 + i;
        return x;
    }
    x ^= x << 3u32;
    x *= 7u32;
    x ^= x >> 11u32;
    return x + mode;
}

[[noinline]] global u32 walk(in u32 x, in u32 n) {
    x = scrub(x, 1u32);
    x = scrub(x, 2u32);
    x = scrub(x, 3u32);
    x = scrub(x, 4u32);
    do {
        x = scrub(x, 5u32);
    } while (--n != 0u32);
    return x;
}

// These calls share a single body and pay for it together.
[[noinline]] global u32 batch(in u32 x) {
    x = scrub(x, 6u32);
    x = scrub(x, 6u32);
    x = scrub(x, 6u32);
    return scrub(x, 6u32);
}

// Keep the entry test live through interprocedural range propagation.
global u32 general(in u32 x, in u32 mode) { return scrub(x, mode); }

global u32 test_entry() {
    if (walk($::runtime(17u32), $::runtime(9u32)) != 2244841439u32) return 1u32;
    if (batch($::runtime(100u32)) != 1128216695u32) return 2u32;
    if (general($::runtime(9u32), $::runtime(0u32)) != 1180491576u32) return 3u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
