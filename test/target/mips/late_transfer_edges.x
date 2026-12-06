// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 edge_literal(in u32 x, in u32 side, in u32 *sink) {
    u32 saved = x;
    if (side & 1u32) {
        if (x != 0u32) saved = 0x8001u32;
    } else if (side & 2u32) {
        saved = 0xffff8001u32;
    }
    if (side & 4u32) *sink = saved;
    return saved ^ x;
}

[[noinline, runtime_only]]
global u32 edge_join(in const u32 *src, in u32 *write, in u32 *read, in u32 bias) {
    u32 old = *src;
    if (old) *write = (bias + old) << 2;
    return (*read ^ bias) + old;
}

[[noinline, runtime_only]]
global u32 join_label(in u32 tag, in u32 x) {
    label where = tag ? join_label::a : join_label::b;
    goto where;
a:
    return x ^ 0x40ff8000u32;
b:
    return x + 0xc0217fffu32;
}

global i32 test_entry() {
    u32 mark = 77u32;
    for (u32 side = 0; side != 8; ++side) {
        for (u32 x = 0; x < 3; ++x) {
            u32 expect = x;
            if ((side & 1u32) && x) expect = 0x8001u32;
            if ((side & 3u32) == 2u32) expect = 0xffff8001u32;
            mark = 77u32;
            if (edge_literal(x, side, &mark) != (expect ^ x) ||
                mark != ((side & 4u32) ? expect : 77u32)) return 1;
        }
    }
    u32 a = 0, b = 7;
    if (edge_join(&a, (u32 *)1uptr, &b, 3) != 4 || b != 7) return 2;
    a = 5;
    if (edge_join(&a, &a, &a, 3) != 40 || a != 32) return 3;
    if (edge_join(&a, &b, &a, 1) != 65 || b != 132) return 4;
    if (join_label(1, 0x1234u32) != 0x40ff9234u32 ||
        join_label(0, 0x8001u32) != 0xc0220000u32) return 5;
    return 0;
}
