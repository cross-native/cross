// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile i32 input = 2;

[[noinline]] static i32 write_through(in i32 initial) {
    i32 cell = initial;
    const i32 *view = &cell;
    *(i32 *)view += 3;
    return cell;
}
$::static_assert(write_through(2) == 5, "write through a cast to a mutable object");

struct inner { u32 a; };
struct outer { const struct inner; i32 b; };

[[noinline]] static i32 write_sibling(in i32 initial) {
    struct outer value = { { 1 }, initial };
    const struct inner *view = &value.inner;
    struct outer *owner = (struct outer *)(struct inner *)view;
    owner->b += 4;
    return value.b;
}
$::static_assert(write_sibling(2) == 6, "the enclosing object's writable member");

global i32 test_entry() { return write_through(input) != 5 || write_sibling(input) != 6; }
global i32 test_main() { return test_entry(); }
