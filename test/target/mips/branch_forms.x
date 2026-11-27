// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 path;

[[noinline]]
static u32 compare(in i32 x, in i32 y) {
    if (x == y) { path = 1u32; return 11u32; }
    if (x < -7i32) { path = 2u32; return 22u32; }
    if (x <= 0i32) { path = 3u32; return 33u32; }
    if ((u32)x > (u32)y) { path = 4u32; return 44u32; }
    if (x >= y) { path = 5u32; return 55u32; }
    if ((u32)x <= 127u32) { path = 6u32; return 66u32; }
    path = 7u32;
    return 77u32;
}

[[noinline]]
static u32 choose(in f32 x, in f32 y, in u32 left, in u32 right) {
    u32 lo = x < y ? left : right;
    u32 hi = x < y ? right : left;
    f32 chosen = x != y ? x : y;
    f32 other = left == right ? x : y;
    return (u32)(x != y) + lo * 3u32 + hi + (chosen == 2.0f32 ? 14u32 : 7u32) + (other == 2.0f32 ? 2u32 : 1u32);
}

global u32 test_entry() {
    if (choose(1.0f32, 2.0f32, 8u32, 5u32) != 39u32) return 8u32;
    if (choose(2.0f32, 1.0f32, 3u32, 3u32) != 29u32) return 9u32;
    if (choose(2.0f32, 2.0f32, 4u32, 5u32) != 35u32) return 10u32;
    if (compare(2i32, 2i32) != 11u32 || path != 1u32) return 1u32;
    if (compare(-8i32, 0i32) != 22u32 || path != 2u32) return 2u32;
    if (compare(-7i32, 0i32) != 33u32 || path != 3u32) return 3u32;
    if (compare(1i32, 0i32) != 44u32 || path != 4u32) return 4u32;
    if (compare(1i32, -1i32) != 55u32 || path != 5u32) return 5u32;
    if (compare(127i32, 129i32) != 66u32 || path != 6u32) return 6u32;
    if (compare(128i32, 129i32) != 77u32 || path != 7u32) return 7u32;
    return 0u32;
}
