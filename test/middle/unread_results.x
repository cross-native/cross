// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Results of private functions that no call reads, and some that one does.

static i32 seen;
[[noinline]] global void note(i32 x) { seen = seen * 3 + x; }

[[noinline]] static i32 unread(i32 a) {
    note(a);
    return a * 1234567;
}
[[noinline]] static i32 read_once(i32 a) {
    note(a);
    return a * 1234567;
}
[[noinline]] static f32 unread_paths(i32 a) {
    if (a > 3) {
        note(a);
        return 1.5f32;
    }
    return (f32)a * 2.5f32;
}
// The recursive call reads the result.
[[noinline]] static i32 recursive(i32 a) {
    if (a <= 0) return 7;
    note(a);
    return recursive(a - 1) + 1;
}
// Every call passes five.
[[noinline]] static i32 scaled(i32 a, i32 by) {
    note(by);
    return a * by;
}

global void ignore(i32 a) {
    (void)unread(a);
    (void)unread(a + 1);
    (void)unread_paths(a);
    (void)read_once(a);
}
global i32 read(i32 a) { return read_once(a) + scaled(a, 5) + scaled(a + 2, 5); }
global i32 descend(i32 a) { return recursive(a); }

global i32 test_entry() {
    ignore(4);
    // 4, 5, 4, 4 as digits in base three.
    if (seen != 4 * 27 + 5 * 9 + 4 * 3 + 4) return 1;
    seen = 0;
    if (read(2) != 2469134 + 10 + 20 || seen != 2 * 9 + 5 * 3 + 5) return 2;
    if (descend(3) != 10) return 3;
    return 0;
}

global i32 test_main() { return test_entry(); }
