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

global u32 test_entry() {
    if (compare(2i32, 2i32) != 11u32 || path != 1u32) return 1u32;
    if (compare(-8i32, 0i32) != 22u32 || path != 2u32) return 2u32;
    if (compare(-7i32, 0i32) != 33u32 || path != 3u32) return 3u32;
    if (compare(1i32, 0i32) != 44u32 || path != 4u32) return 4u32;
    if (compare(1i32, -1i32) != 55u32 || path != 5u32) return 5u32;
    if (compare(127i32, 129i32) != 66u32 || path != 6u32) return 6u32;
    if (compare(128i32, 129i32) != 77u32 || path != 7u32) return 7u32;
    return 0u32;
}
