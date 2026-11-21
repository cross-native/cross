// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pairs of objects with disjoint lifetimes: the inlined copies of `q`
// (declared), two compound literals in sibling blocks (temporaries), and two
// `stack` objects, which never share storage.

struct block16 {
    u32 words[16];
};

[[noinline]] static void fill(in struct block16 *b, in u32 v) {
    for (u32 i = 0u32; i < 16u32; ++i) b->words[i] = v + i;
}

[[noinline]] static u32 sum(in const struct block16 *b) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) s = s + b->words[i];
    return s;
}

[[always_inline]] static u32 probe(in u32 v) {
    struct block16 q;
    fill(&q, v);
    return sum(&q);
}

global u32 copies(in u32 a, in u32 b) { return probe(a) + probe(b); }

global u32 literals(in u32 a) {
    u32 r = 0u32;
    {
        r = r + sum(&(struct block16){ .words = { a, 1u32 } });
    }
    {
        r = r + sum(&(struct block16){ .words = { a, 2u32 } });
    }
    return r;
}

global u32 stacks(in u32 a) {
    u32 r = 0u32;
    {
        stack struct block16 x;
        fill(&x, a);
        r = r + sum(&x);
    }
    {
        stack struct block16 y;
        fill(&y, a + 1u32);
        r = r + sum(&y);
    }
    return r;
}
