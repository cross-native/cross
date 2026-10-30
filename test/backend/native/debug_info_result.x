// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A record variable that every return returns lives in the caller's memory
// for the result, which debugging information reaches through the hidden
// result pointer.

struct block { u32 v[16]; };

[[noinline]] global struct block made(in u32 x) {
    struct block r = {};
    r.v[0] = x;
    r.v[5] = x + 1u32;
    return r;
}

global volatile u32 seed = 41u32;

global i32 result_entry() {
    struct block b = made(seed);
    return (i32)(b.v[0] + b.v[5]) - 83;
}
