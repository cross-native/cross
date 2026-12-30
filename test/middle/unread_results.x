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


// A result in several registers, in memory or on a register stack.
[[noinline]] static i64 unread_long(i32 a) {
    note(a);
    return (i64)a * 1234567890123;
}
[[noinline]] static i128 unread_wide(i32 a) {
    note(a);
    if (a > 100) return (i128)a << 77;
    return (i128)a * 1234567890123;
}
[[noinline]] static f64 unread_double(i32 a) {
    note(a);
    return (f64)a * 0.75;
}
[[noinline]] static i32 *unread_pointer(i32 a) {
    note(a);
    return a > 2 ? &seen : (i32 *)0;
}
#ifdef __x86_64__
[[noinline]] static f128 unread_quad(i32 a) {
    note(a);
    return (f128)a;
}
[[noinline]] static f80 unread_extended(i32 a) {
    note(a);
    return (f80)a * (f80)0.75;
}
#endif

global void ignore_wide(i32 a) {
    (void)unread_long(a);
    (void)unread_wide(a + 1);
#ifdef __x86_64__
    (void)unread_quad(0);
    (void)unread_extended(0);
    (void)unread_quad(0);
#endif
    (void)unread_pointer(a + 2);
    (void)unread_double(a);
}

global void ignore(i32 a) {
    (void)unread(a);
    (void)unread(a + 1);
    (void)unread_paths(a);
    (void)read_once(a);
}
global i32 read(i32 a) { return read_once(a) + scaled(a, 5) + scaled(a + 2, 5); }
global i32 descend(i32 a) { return recursive(a); }

// Only the branch of a later block reads the result.
[[noinline]] static bool chosen(i32 a) {
    note(a);
    return a % 7 == 3;
}
[[noinline]] global i32 choose(i32 a, i32 n) {
    const bool counts = chosen(a);
    for (i32 i = 0; i < n; i++) {
        if (counts) note(i); else note(2);
    }
    return seen;
}

global i32 test_entry() {
    ignore(4);
    // 4, 5, 4, 4 as digits in base three.
    if (seen != 4 * 27 + 5 * 9 + 4 * 3 + 4) return 1;
    seen = 0;
    if (read(2) != 2469134 + 10 + 20 || seen != 2 * 9 + 5 * 3 + 5) return 2;
    if (descend(3) != 10) return 3;
    seen = 0;
    ignore_wide(1);
#ifdef __x86_64__
    if (seen != 729 + 2 * 243 + 3 * 3 + 1) return 4;
#else
    if (seen != 27 + 2 * 9 + 3 * 3 + 1) return 4;
#endif
    seen = 0;
    if (choose(3, 3) != 3 * 27 + 0 * 9 + 1 * 3 + 2) return 5;
    seen = 0;
    if (choose(4, 2) != 4 * 9 + 2 * 3 + 2) return 6;
    return 0;
}

global i32 test_main() { return test_entry(); }
