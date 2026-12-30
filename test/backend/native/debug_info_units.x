// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct Four { u32 v[4]; };
global struct Four table[8];
global u32 check(u32 z);
global u32 words(u32 source, u32 dest, u32 n) {
    u32 old = check(source);
    for (u32 k = 0; k < n; ++k) {
        if (old & 1) {
            table[3] = table[dest & 7];
            old = k;
            old ^= check(old);
        }
    }
    return old;
}
global u32 read_word(u32 *at);
global u32 odd(u32 x, u32 b) {
    u32 saved = x;
    u32 tmp = b;
    saved ^= x + b;
    if (x & 1) {
        return read_word(&tmp) + saved;
    }
    return saved;
}

global u32 latest;
global u32 fetch(u32 offset) {
    offset *= offset;
    u32 word = latest;
    return word + offset;
}
