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
    return 0;
}

global i32 test_main() { return test_entry(); }
