// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 call(u32 x);
global u32 update(u32 n, u32 *p) {
    u32 accum = 0;
    while (n-- != 0) {
        u32 x = *p++;
        if (x == 3) {
            accum = call(n);
        } else if (x != 0) {
            accum += x;
        }
    }
    return accum;
}

global i32 apply(i8 *p, i8 low, i8 high, u32 n) {
    u32 h = 3;
    for (u32 k = 0; k < n; ++k) {
        i8 next = p[k];
        h = h * 31 + (u32)next;
        low = low < next ? low : next;
        high = high > next ? high : next;
    }
    return (i32)h + low + high;
}

global u32 sink;
global u32 arms(u32 x, u32 h) {
    if (x & 1) {
        h ^= 37;
        sink = h;
    } else {
        sink = x;
    }
    return h + sink;
}
