// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct point { i32 x, y; };

[[noinline]] global i32 pick(const i32 *a, const i32 *b, u32 c) {
    return c ? *a : *b;
}

[[noinline]] global f32 real(const f32 *a, const f32 *b, u32 c) {
    return c ? *a : *b;
}

[[noinline]] global i32 field(const struct point *a, const struct point *b, u32 c) {
    return c ? a->y : b->y;
}

[[noinline]] global i32 product(const struct point *a, const struct point *b, u32 c) {
    i32 x, y;
    if (c) {
        x = a->x;
        y = a->y;
    } else {
        x = b->x;
        y = b->y;
    }
    return x * y;
}

// One operand of the first load varies. The second always uses a.
[[noinline]] global i32 shared(const struct point *a, const struct point *b, u32 c) {
    i32 x, y;
    if (c) {
        x = a->x;
        y = a->y;
    } else {
        x = b->x;
        y = a->y;
    }
    return x * y;
}

[[noinline]] global i32 element(const i32 *p, i32 i, i32 j, u32 c) {
    return c ? p[i] : p[j];
}

[[noinline]] global i32 update(i32 *a, i32 *b, u32 c) {
    i32 x;
    if (c) {
        x = *a;
        *a = 19;
    } else {
        x = *b;
        *b = 47;
    }
    return x;
}

[[noinline]] global i32 device(const volatile i32 *a, const volatile i32 *b, u32 c) {
    return c ? *a : *b;
}

[[noinline]] global i32 different(const struct point *a, const struct point *b, u32 c) {
    return c ? a->x : b->y;
}

global i32 test_entry() {
    struct point a = { 2, 3 }, b = { 5, 7 };
    i32 values[2] = { 4, 8 };
    f32 z = 9.5;
    if (pick(&a.x, 0, 1) != 2 || pick(0, &b.x, 0) != 5) return 1;
    if (real(&z, 0, 1) != z || real(0, &z, 0) != z) return 2;
    if (field(&a, 0, 8) != 3 || field(0, &b, 0) != 7) return 3;
    if (product(&a, 0, 1) != 6 || product(0, &b, 0) != 35) return 4;
    if (element(values, 0, 1, 3) != 4 || element(values, 0, 1, 0) != 8) return 5;
    if (device(&a.x, 0, 5) != 2 || device(0, &b.x, 0) != 5) return 6;
    if (different(&a, &b, 1) != 2 || different(&a, &b, 0) != 7) return 7;
    if (update(&a.x, 0, 1) != 2 || update(0, &b.x, 0) != 5) return 8;
    if (a.x != 19 || b.x != 47) return 9;
    if (shared(&a, &b, 1) != 57 || shared(&a, &b, 0) != 141) return 10;
    return 0;
}

global i32 test_main() { return test_entry(); }
