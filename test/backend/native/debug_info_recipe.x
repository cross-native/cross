// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep the address of the array live across calls with mixed arguments.
struct Pair { f64 x; i64 a; };
static u32 g[16] = { 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 377, 610, 987, 1597 };

global u64 start(u32 p0, i16 p1, f64 p2, i64 p3, f64 p4, i32 p5, i32 p6, u32 p7, i32 p8);
global i32 adjust(u32 * p0, u64 p1, i64 p2);
global i32 combine(struct Pair p0, i32 p1, i64 p2, i32 p3, u32 * p4, struct Pair p5);
global u32 (*callback)(i32, u8, u32, struct Pair, u32, f32) ;

[[noinline]] static struct Pair pair(f64 x, i64 a) {
    struct Pair r = { x, a };
    return r;
}

global u32 rebuild(u32 a, u32 b, u32 c) {
    f64 x = (f64)(i32)(a & 1023);
    i64 y = (i64)((u64)b * 0x100000001 ^ c);
    u32 *q = &g[6];
    u32 h = 73;
    c = 172;
    g[(u32)((u64)(2)) & 15] += (u32)(q[1]);
    u64 first = start(b, (i16)(h), x, y, x, (i32)(1), (i32)(-1), b, (i32)(87));
    i32 second = adjust(q, first, (i64)(3));
    i32 result = combine(pair((f64)(i32)((u32)(q[1]) & 1023), y), (i32)(28029),
                         (i64)((u32)(c) * (u32)(a)), second, &g[14], pair(x, y));
    for (u32 i = 0; i < 2; i++) {
        if ((u32)(y) & 1) {
            callback((i32)(b), (u8)(21), i, pair(x, y), c, (f32)15);
        }
        g[(u32)(q[0]) & 15] = (u32)(result);
    }
    return result;
}
