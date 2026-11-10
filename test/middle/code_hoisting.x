// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A pure expression that every successor of a branch computes moves into
// the branch, once (-fcode-hoisting): the scaled index of a record array
// that both arms of a test address, also through a chain of branches and
// when one arm stores or calls first. Divisions and operations that may
// raise a trapped floating exception keep their place. test_entry returns
// zero when every result matches, and AArch64 calls it through test_main.
// It runs with -fno-eval-calls, so that the calls run.

// 20 bytes: the index scales by shifts and an addition.
struct cell { i32 a; i32 b; i32 c; i32 d; i32 e; };

global struct cell cells[6];
global i32 seen;

[[noinline]] static void note(i32 k) { seen = seen + k; }

[[noinline]] global i32 pick(in const struct cell *c, i32 i, i32 which) {
    if (which != 0) return c[i].b + which;
    return c[i].d - which;
}

// The arms of the second test, and the code after both tests, address the
// element the first test's arms do.
[[noinline]] global i32 chain(in struct cell *c, i32 i, i32 x, i32 y) {
    i32 r = 0;
    if (x > 0) r = c[i].a;
    else r = c[i].e;
    if (y > 0) r += c[i].b;
    else r -= c[i].c;
    return r + c[i].d;
}

// One arm stores and calls before it addresses the element.
[[noinline]] global i32 after_effects(in struct cell *c, i32 i, i32 x) {
    if (x > 0) {
        c[0].a = x;
        note(x);
        return c[i].b;
    }
    return c[i].c;
}

[[noinline]] global i32 divided(i32 a, i32 b, i32 x) {
    if (x > 0) return a / b + 1;
    return a / b - 1;
}

[[noinline]] global f32 scaled(f32 a, f32 b, i32 x) {
    if (x > 0) {
        note(1);
        return a * b + 1.0f32;
    }
    return a * b - 1.0f32;
}

global u32 test_entry() {
    for (i32 i = 0; i < 6; i++) {
        cells[i].a = i;
        cells[i].b = 10 * i;
        cells[i].c = 100 * i;
        cells[i].d = 1000 * i;
        cells[i].e = -i;
    }
    if ($::runtime(pick(cells, 3, 2)) != 32) return 1u32;
    if ($::runtime(pick(cells, 4, 0)) != 4000) return 2u32;
    if ($::runtime(chain(cells, 2, 1, 1)) != 2 + 20 + 2000) return 3u32;
    if ($::runtime(chain(cells, 5, 0, 0)) != -5 - 500 + 5000) return 4u32;
    if ($::runtime(chain(cells, 1, 0, 3)) != -1 + 10 + 1000) return 5u32;
    seen = 0;
    if ($::runtime(after_effects(cells, 0, 7)) != 0 || cells[0].a != 7 || seen != 7) return 6u32;
    if ($::runtime(after_effects(cells, 2, 7)) != 20 || seen != 14) return 7u32;
    if ($::runtime(after_effects(cells, 3, -1)) != 300) return 8u32;
    if ($::runtime(divided(17, 5, 1)) != 4 || $::runtime(divided(17, 5, 0)) != 2) return 9u32;
    seen = 0;
    if ($::runtime(scaled(1.5f32, 4.0f32, 1)) != 7.0f32 || seen != 1) return 10u32;
    if ($::runtime(scaled(1.5f32, 4.0f32, 0)) != 5.0f32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
