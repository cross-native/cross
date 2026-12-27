// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct row { f32 x, y, z, w; };
struct point { f32 x, y; };
struct corners { struct point p[4]; };

[[noinline]] global void product(struct row *dst, const struct row *x, const struct row *y) {
    const struct row a = *x, b = *y;
    *dst = (struct row){ a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w };
}

[[noinline]] global f32 shared(struct row *dst, const struct row *x, f32 k) {
    const struct row a = *x;
    *dst = (struct row){ a.x * k, a.y * k, a.z * k, a.w * k };
    return a.z;
}

// The products, like the loads, carry the const qualifier.
[[noinline]] global f32 squared_length(const f32 *a) {
    return a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
}

[[noinline]] global void shifted(f32 *dst, const f32 *x) {
    dst[0] = x[0] + 1;
    dst[1] = x[1] + 1;
    dst[2] = x[2] + 1;
    dst[3] = x[3] + 1;
}

[[noinline]] global void ordered(volatile f32 *dst, const f32 *x) {
    dst[0] = x[0] + 1;
    dst[1] = x[1] + 1;
    dst[2] = x[2] + 1;
    dst[3] = x[3] + 1;
}

// A rejected early arithmetic group must leave no unattached values.
[[noinline]] global void rotate(struct corners *r, const struct corners *q, struct point turn, struct point p) {
    for (i32 i = 0; i < 4; ++i) {
        const struct point a = q->p[i];
        r->p[i] = (struct point){ turn.x * a.x - turn.y * a.y + p.x, turn.y * a.x + turn.x * a.y + p.y };
    }
}

[[noinline]] global struct row row_by_value(struct row a, struct row b) {
    return (struct row){ a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w };
}

[[noinline]] global f32 dot_by_value(struct row a, struct row b) {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

[[noinline]] global struct point pair_by_value(struct point a, struct point b) {
    return (struct point){ a.x - b.x, a.y - b.y };
}

struct rows { f32 a, b, c, d, e, f, g, h; };
[[noinline]] global void scale_rows(struct rows *d, const struct rows *p, f32 k) {
    const struct rows r = *p;
    *d = (struct rows){ r.a * k, r.b * k, r.c * k, r.d * k,
                        r.e * k, r.f * k, r.g * k, r.h * k };
}

// Each step reads the previous one twice, so the values form a graph with
// 2^64 paths.
static inline f32 step(f32 a, f32 b) { return (a * b + a) * b + b; }
static inline f32 step8(f32 a, f32 b) {
    return step(step(step(step(step(step(step(step(a, b), b), b), b), b), b), b), b);
}
[[noinline]] global f32 chain(f32 a, f32 b) {
    return step8(step8(step8(step8(step8(step8(step8(step8(a, b), b), b), b), b), b), b), b);
}

global i32 test_entry() {
    struct row a = { 1, 2, 3, 4 }, b = { 4, 5, 6, 7 };
    product(&a, &a, &b);
    if (a.x != 4 || a.y != 10 || a.z != 18 || a.w != 28) return 1;
    if (shared(&a, &a, -2) != 18 || a.x != -8 || a.z != -36 || a.w != -56) return 2;
    f32 t[5] = { 10, 0, 0, 0, 0 };
    shifted(t + 1, t);
    if (t[1] != 11 || t[2] != 12 || t[3] != 13 || t[4] != 14) return 3;
    ordered(t, t + 1);
    if (t[0] != 12 || t[3] != 15) return 4;
    struct corners q = { { { 1, 2 }, { 3, 4 }, { 5, 6 }, { 7, 8 } } };
    rotate(&q, &q, (struct point){ 0, 1 }, (struct point){ 1, 2 });
    if (q.p[0].x != -1 || q.p[3].y != 9) return 5;
    struct row r = row_by_value(a, b);
    if (r.x != -32 || r.y != -100 || r.z != -216 || r.w != -392) return 6;
    a = (struct row){ 67108864, 1, -67108864, 2 };
    b = (struct row){ 1, 1, 1, 1 };
    if (dot_by_value(a, b) != 2) return 7;
    const struct point diff = pair_by_value(q.p[3], q.p[0]);
    if (diff.x != -6 || diff.y != 6) return 8;
    struct rows wide = { 1, 2, 3, 4, 5, 6, 7, 8 };
    scale_rows(&wide, &wide, -2);
    if (wide.a != -2 || wide.d != -8 || wide.e != -10 || wide.h != -16) return 9;
    if (squared_length(t) != 509) return 10;
    if (chain(5, -1) != -1) return 11;
    return 0;
}

global i32 test_main() { return test_entry(); }
