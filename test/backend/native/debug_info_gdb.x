// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 add_one(in i32 x) {
    i32 y = x + 1;
    return y;
}

namespace calc { [[noinline]] global i32 twice(in i32 x) {
    i32 a = add_one(x);
    return add_one(a) + a;
}

static i32 doubled(i32 x) {
    return add_one(x) * 2;
} }

global i32 entry(in i32 seed) {
    i32 total = calc::twice(seed);
    return calc::doubled(total) + (i32)made((u32)total).v[1];
}

struct block { u32 v[16]; };

// The result lives in the caller's memory, which the hidden pointer addresses.
[[noinline]] global struct block made(in u32 x) {
    struct block r = {};
    r.v[1] = x * 3u32;
    return r;
}
