// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A constant is stored, waits through a call and is then an argument. The
// allocator may keep it in the argument's register and save it around the
// call; the store can take the constant itself, but the argument needs it.
static u32 rows[16];
static u32 last;

[[noinline]] static u32 look(in const u32 *p) { return *p * 3 + rows[1]; }

[[noinline]] static void edit(u32 *p, u32 x) {
    *p = *p * 5 + x;
    last = x;
}

[[noinline]] static u32 mixed(u32 a, u32 b, u32 c) {
    u32 h = 1;
    u32 first = c * rows[15];
    h ^= look(&first);
    u32 second = 3450;
    h ^= look(&second);
    if (a != first) edit(&second, second);
    u32 third = c;
    for (u32 i = 0; i < 4; i++) {
        if (rows[h & 15] + b / (third | 1) > h * first) third = rows[h / (a / (h | 1) | 1) & 15];
        second = 1116;
    }
    return h + look(&second) + third;
}

global i32 test_entry() {
    u32 sum = mixed(7, 5, 3);
    if (last != 3450) return 1;
    last = 0;
    sum += mixed(0, 5, 3);
    return last == 0 && sum != 0 ? 0 : 2;
}

global i32 test_main() { return test_entry(); }
