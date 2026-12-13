// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep a value across a call and both sides of a join, then reuse scratch
// storage in a long sequence with a small live set.
[[noinline]] static u32 step(u32 x) { return x * 3u32 + 1u32; }

#define FOUR(body) body body body body
[[noinline]] global u32 accumulate(u32 start, u32 limit) {
    u32 total = start;
    for (u32 i = 0; i < limit; ++i) {
        total = (total + i) ^ (i & 1u32 ? step(total) : step(i));
        FOUR(FOUR(FOUR(total = total * 3u32 + i;)))
    }
    return total + start;
}

global u32 test_entry() {
    u32 total = 7;
    for (u32 i = 0; i < 9u32; ++i) {
        u32 arg = i & 1u32 ? total : i;
        total = (total + i) ^ (arg * 3u32 + 1u32);
        for (u32 n = 0; n < 64u32; ++n) total = total * 3u32 + i;
    }
    return accumulate(7, 9) == total + 7u32 ? 0 : 1;
}
