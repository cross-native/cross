// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global f32 lane[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
global volatile u32 keys[4] = {3, 5, 7, 11};

[[noinline, link_name("rotate_values")]]
static void rotate_values(f32 *a, f32 *b, f32 *c, f32 *d,
                          f32 *e, f32 *f, f32 *g, f32 *h) {
    f32 p = *a, q = *b, r = *c, s = *d;
    f32 t = *e, u = *f, v = *g, w = *h;
    *a = q + 1;
    *b = r + 1;
    *c = s + 1;
    *d = t + 1;
    *e = u + 1;
    *f = v + 1;
    *g = w + 1;
    *h = p + 1;
}

[[noinline]]
static f32 weighted(f32 *a, f32 *b, f32 *c, f32 *d, f32 *e,
                    f32 *f, f32 *g, f32 *h, f32 *i, f32 *j) {
    return *a + 2 * *b + 3 * *c + 4 * *d + 5 * *e +
           6 * *f + 7 * *g + 8 * *h + 9 * *i + 10 * *j;
}

[[noinline, link_name("callback")]]
static u32 bump(u32 x) { return x + 2; }
global u32 (*volatile next_key)(u32) = bump;

[[noinline, link_name("read_key")]]
static u32 read_key(u32 i) { return keys[i]; }

[[noinline]]
static u32 walk_keys(u32 n) {
    if (!n) return next_key(1);
    return walk_keys(n - 1) + read_key(n - 1);
}

[[noinline]]
static bool busy(f32 *p) {
    u32 a = keys[0], b = keys[1], c = keys[2], d = keys[3];
    f32 x = p[0], y = p[1], z = p[2];
    for (u32 i = 0; i < 8; ++i)
        rotate_values(p, p+1, p+2, p+3, p+4, p+5, p+6, p+7);
    return a == 3 && b == 5 && c == 7 && d == 11 &&
           x == 9 && y == 10 && z == 11;
}

global volatile f32 singles[8] = {1, 2, 3, 4, 5, 6, 7, 8};
global volatile f64 doubles[2] = {40, 2};

// Where a double takes a pair of registers, its odd half changes too, which
// a caller may have given to a float.
[[noinline]]
static i32 sum_doubles() { return (i32)(doubles[0] + doubles[1]); }

[[noinline]]
static i32 across_pairs() {
    f32 a = singles[0], b = singles[1], c = singles[2], d = singles[3];
    f32 e = singles[4], f = singles[5], g = singles[6], h = singles[7];
    i32 sum = sum_doubles();
    return sum + (i32)(a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h);
}

// Twelve values are live after the last load.
[[noinline, link_name("blend")]]
static f32 blend(const volatile f32 *p) {
    const f32 a = p[0], b = p[1], c = p[2], d = p[3], e = p[4], f = p[5];
    const f32 g = p[6], h = p[7], i = p[0], j = p[1], k = p[2], l = p[3];
    return l + 2 * k + 3 * j + 4 * i + 5 * h + 6 * g + 7 * f + 8 * e + 9 * d + 10 * c + 11 * b + 12 * a;
}

[[noinline]]
static f32 accumulate(const volatile f32 *p, u32 n) {
    f32 a = 0, b = 0, c = 0, d = 0, e = 0, f = 0, g = 0, h = 0;
    for (u32 i = 0; i < n; ++i) {
        a += blend(p); b += a; c += b; d += c;
        e += d; f += e; g += f; h += g;
    }
    return a + b + c + d + e + f + g + h;
}

global i32 test_entry() {
    f32 *p = lane;
    for (u32 i = 0; i < 8; ++i)
        rotate_values(p, p+1, p+2, p+3, p+4, p+5, p+6, p+7);
    if (!busy(p)) return 1;
    // Two full rotations added sixteen to the first eight values.
    if (weighted(p, p+1, p+2, p+3, p+4, p+5, p+6, p+7, p+8, p+9) != 961) return 2;
    if (walk_keys(4) != 29) return 3;
    if (across_pairs() != 246) return 4;
    if (accumulate(singles, 4) != 140296) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
#ifdef CHECK_MS
global f64 ms_entry() { return test_entry() == 0 ? 0.0 : 1.0; }
#endif

#ifdef CHECK_FIXED
[[noinline]] static u32 combine(u32 x, u32 y, f64 a, f64 b) {
    return x + 7 * y + (u32)(a + 2 * b);
}

global u32 outer(u32 x, u32 y, f64 a, f64 b) {
    return 1 + combine(x, y, a, b);
}
#endif
