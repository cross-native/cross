// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "known_call_probes.x"

[[noinline]] i32 outside(i32 x) { return x - 100; }

// Pointers that do change.
static struct Operations changing = { thrice, quarter, 1 };
[[noinline]] static void swap_operations(struct Operations *o) {
    Operation kept = o->go;
    o->go = o->back;
    o->back = kept;
}
static i32 after_swap(i32 x) {
    struct Operations o = { thrice, quarter, 0 };
    i32 before = o.go(x);
    swap_operations(&o);
    return before * 1000 + o.go(x);
}
static i32 through_alias(i32 x) {
    struct Operations o = { thrice, quarter, 0 };
    Operation *p = &o.go;
    *p = outside;
    return o.go(x) + o.back(x);
}
static i32 changing_loop(i32 n) {
    Operation f = thrice;
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) {
        sum = sum * 2 + f(i);
        if (i == 2) f = quarter;
    }
    return sum;
}
static i32 changing_field(i32 n) {
    struct Walk w = { thrice, quarter, n };
    i32 sum = 0;
    for (i32 i = 0; i < w.count; ++i) {
        sum = sum * 2 + w.step(i);
        if (i == 2) w.step = w.done;
    }
    return sum;
}

// Contents that come from the caller.
[[noinline]] static i32 by_value(struct Walk w, i32 k) {
    if (k) w.step = thrice;
    return w.step(16);
}
[[noinline]] static i32 by_cell(Operation f, i32 k) {
    if (k) f = thrice;
    return f(16);
}
[[noinline]] static i32 by_output(out struct Walk w, i32 k) {
    w.step = quarter;
    if (k) w.step = thrice;
    w.done = quarter;
    w.count = 1;
    return w.step(16);
}

// A callback that can change the record that holds it.
struct Machine { i32 (*run)(struct Machine *m, i32 x); i32 left; };
static i32 last(struct Machine *m, i32 x) { m->left = 0; return x * 10; }
static i32 first(struct Machine *m, i32 x) { m->run = last; --m->left; return x + 1; }
static i32 drive(i32 x) {
    struct Machine m = { first, 3 };
    while (m.left) x = m.run(&m, x);
    return x;
}

// Inlining cannot always grant what always_inline asks of a call that is
// indirect in the source.
[[always_inline]] static i32 down(struct Machine *m, i32 x) {
    return x > 0 ? 1 + m->run(m, x - 1) : 0;
}
static i32 count_down(i32 x) { struct Machine m = { down, 0 }; return m.run(&m, x); }

// Other interfaces.
struct Pair { i32 a; i32 b; f64 c; };
static struct Pair both(i32 a, i32 b) { struct Pair p = { a, b, 0.5 }; return p; }
static struct Pair pair_of(struct Pair (*f)(i32, i32), i32 a) { return f(a, a + 1); }
static void split(i32 x, out i32 high, inout i32 low) { high = x >> 4; low += x & 15; }
static i32 split_with(void (*f)(i32, out i32, inout i32), i32 x) {
    i32 high;
    i32 low = 1;
    f(x, high, low);
    return high * 100 + low;
}
static f64 scale(f32 x, i64 y) { return x * (f64)y; }
static const struct { f64 (*of)(f32, i64); } scaling = { scale };
[[weak]] global i32 weak_step(i32 x) { return x + 4; }
static i32 no_operation(void) { return 0; }
static i32 null_checks(void) {
    static i32 object;
    i32 local = 3;
    i32 *p = &object, *q = &local;
    return (p != 0) + (q != 0) * 2 + (no_operation != 0) * 4 + (p == q) * 8 + (p == &object) * 16;
}

global i32 test_entry() {
    if (through_argument(5) != 16 || through_record(8) != 33) return 1;
    if (through_object(9) != 2 || through_array(-8) != -2 || through_pointer(16) != 4) return 2;
    if (through_variable(4) != 12 || through_arms(4, 1) != 12 || through_arms(3, 0) != 9) return 3;
    if (through_local_record(4) != 18 || through_fields(9) != 18 || through_fields(0) != 0) return 4;
    if (through_private(1) != (9 ^ 39) || through_result(12) != 3) return 5;
    if (tested(2) != 6 || compared(3) != 9) return 6;
    if (unknown_arms(8, 1) != 24 || unknown_arms(8, 0) != 2) return 7;
    if (unknown_index(8, 0) != 24 || unknown_index(8, 1) != 2 || unknown_volatile(5) != 15) return 8;
    if (after_swap(8) != 24002 || through_alias(8) != -90) return 9;
    if (changing_loop(6) != 99 || changing_field(6) != 99) return 10;
    if (drive(4) != 50 || count_down(6) != 6) return 11;
    struct Pair p = pair_of(both, 7);
    if (p.a != 7 || p.b != 8 || p.c != 0.5) return 12;
    if (split_with(split, 0x35) != 306) return 13;
    if (scaling.of(1.5f32, 6) != 9.0) return 14;
    Operation weak_operation = weak_step;
    if (weak_operation(3) != 7 || null_checks() != 23) return 15;
    if (changing.go(4) != 12) return 16;
    swap_operations(&changing);
    if (changing.go(4) != 1 || changing.back(4) != 12) return 17;
    struct Walk given = { quarter, thrice, 3 }, taken;
    if (by_value(given, 0) != 4 || by_value(given, 1) != 48) return 18;
    if (by_cell(quarter, 0) != 4 || by_cell(quarter, 1) != 48) return 19;
    if (by_output(taken, 0) != 4 || taken.step(16) != 4) return 20;
    if (by_output(taken, 1) != 48 || taken.step(16) != 48) return 21;
    return 0;
}

global i32 test_main() { return test_entry(); }
