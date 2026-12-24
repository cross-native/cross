// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Calls through pointers whose target the compiler can know.

typedef i32 (*Operation)(i32);
struct Operations { Operation go; Operation back; i32 count; };
struct Walk { Operation step; Operation done; i32 count; };

i32 outside(i32 x);
static i32 thrice(i32 x) { return x * 3; }
static i32 quarter(i32 x) { return x >> 2; }

// An argument of a helper.
static i32 apply(Operation f, i32 x) { return f(x) + 1; }
global i32 through_argument(i32 x) { return apply(thrice, x); }

// Immutable objects.
static const struct Operations operations = { thrice, quarter, 7 };
static const Operation single = quarter;
static const Operation list[3] = { thrice, quarter, outside };
global i32 through_record(i32 x) { return operations.go(x) + operations.back(x) + operations.count; }
global i32 through_object(i32 x) { return single(x); }
global i32 through_array(i32 x) { return list[1](x); }
global i32 through_pointer(i32 x) { const struct Operations *o = &operations; return o->back(x); }

// Variables with one possible value.
global i32 through_variable(i32 x) { Operation f = thrice; return f(x); }
global i32 through_arms(i32 x, i32 k) { Operation f; if (k) f = thrice; else f = thrice; return f(x); }

// A record that describes a walk.
static i32 walk(struct Walk *w) {
    i32 sum = 0;
    for (i32 i = 0; i < w->count; ++i) sum += w->step(i);
    if (w->done) sum = w->done(sum);
    return sum;
}
global i32 through_local_record(i32 n) { struct Walk w = { thrice, 0, n }; return walk(&w); }
global i32 through_fields(i32 n) {
    struct Walk w;
    w.step = quarter;
    w.done = thrice;
    w.count = n;
    return walk(&w);
}

// A helper that every call passes the same function.
[[noinline]] static i32 twice(Operation f, i32 x) { return f(x) + f(x + 1); }
global i32 through_private(i32 x) { return twice(thrice, x) ^ twice(thrice, x + 5); }

// A function that returns one.
static Operation pick(void) { return quarter; }
global i32 through_result(i32 x) { return pick()(x); }

// Tests of the pointer.
global i32 tested(i32 x) { Operation f = thrice; return f ? f(x) : 0; }
global i32 compared(i32 x) { Operation f = thrice; return f == thrice ? f(x) : 0; }

// Still unknown.
global i32 unknown_arms(i32 x, i32 k) { Operation f; if (k) f = thrice; else f = quarter; return f(x); }
global i32 unknown_index(i32 x, u32 k) { return list[k & 1](x); }
global i32 unknown_volatile(i32 x) { volatile Operation f = thrice; return f(x); }
