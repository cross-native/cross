// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Pair { u32 x; u32 y; };
static struct Pair pairs[4];

static struct Pair make(u32 a) {
    struct Pair p = {a, a + 5};
    return p;
}

[[noinline]] static struct Pair take(struct Pair pair) {
    pair.y += pair.x;
    return pair;
}

global u32 peeled(u32 a, u32 b) {
    u32 h = a;
    for (u32 i = 0; i < 4; i++) pairs[i] = make(a + i * 31);
    for (u32 index = 0; index < 3; index++) {
        if ((index & 2) != 0) {
            h += take((b & 1) != 0 ? pairs[index] : make(index * 11 + a)).y;
        }
    }
    return h;
}

global u32 weigh(u32 a, u32 b, u32 n) {
    u32 h = b;
    for (u32 i = 0; i < n; i++) {
        h += i;
        h ^= $::bswap(a);
    }
    return h;
}

global u32 gather(u32 *p, u32 x, u32 n) {
    u32 result = 0;
    for (u32 i = 0; i < n; i++) {
        result += i;
        result ^= p[(x & 15) + 9];
    }
    return result;
}
