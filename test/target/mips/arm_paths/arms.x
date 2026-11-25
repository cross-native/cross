// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Bucket { u32 low; u32 high; };

[[noinline]] global struct Bucket *stamp(struct Bucket *p, u32 key, u32 mode) {
    if (mode != 0) {
        p->low = key + 37;
        p->high = key ^ 91;
    } else {
        p->low = key - 13;
        p->high = key | 256;
    }
    return p + 1;
}

struct Grid { i32 pitch; i32 *values; };

[[noinline]] global i32 lookup_cell(struct Grid *g, i32 offset, i32 enabled) {
    if (enabled == 0) return -1;
    return g->values[offset * g->pitch];
}

[[noinline]] global u32 bucket_score(u32 *entries, u32 bias, u32 indexed) {
    u32 i = entries[0];
    u32 adjustment = bias + 3;
    if (indexed) return entries[i] + adjustment;
    return i - adjustment;
}

global i32 test_entry() {
    struct Bucket cells[3];
    struct Bucket *p = stamp(&cells[0], 80, 1);
    if (p != &cells[1] || cells[0].low != 117 || cells[0].high != 11) return 1;
    p = stamp(p, 44, 0);
    if (p != &cells[2] || cells[1].low != 31 || cells[1].high != 300) return 2;
    i32 a[7] = { 19, -2, 7, 41, 0, 9, -53 };
    struct Grid g;
    g.pitch = 3;
    g.values = &a[3];
    if (lookup_cell(&g, -1, 1) != 19 || lookup_cell(&g, 1, 1) != -53) return 3;
    if (lookup_cell((struct Grid *)0, 123, 0) != -1) return 4;
    u32 entries[3] = { 2, 18, 51 };
    if (bucket_score(&entries[0], 5, 1) != 59) return 5;
    if (bucket_score(&entries[0], 5, 0) != (u32)-6) return 6;
    return 0;
}
