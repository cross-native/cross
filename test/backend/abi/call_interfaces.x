// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, link_name("adjust")]]
static void adjust_cell(in i32 ignored, in i32 offset, inout i32 cell, out i32 copy) {
    cell = cell + offset;
    copy = cell ^ 12;
}

[[noinline, link_name("addressed")]]
static i32 callback(in i32 x) { return x * 7; }
global i32 (*saved_callback)(in i32) = callback;

[[noinline, abi("x"), link_name("specified")]]
static i32 specified(in i32 x) { return x + 3; }

[[noinline, link_name("variable")]]
static i32 varying(in i32 first, ...) { return first; }

[[noinline, weak]] global i32 replaceable(in i32 x) { return x - 2; }

struct Pair { i32 x; i32 y; };
[[noinline, link_name("pair_sum")]]
static i32 pair_sum(in struct Pair pair) { return pair.x + pair.y; }

global i32 entry(in i32 x, in struct Pair pair) {
    i32 cell = x;
    i32 copy;
    // The unused input also has a uniform value, but no read was replaced.
    adjust_cell(42, -7, cell, copy);
    return copy + cell + specified(x) + varying(x, x) + replaceable(x) + pair_sum(pair);
}

static i32 unused() { return 9; }
