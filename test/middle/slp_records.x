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

struct triple { f32 x, y, z; };
[[noinline]] global struct triple scale_three(struct triple v, f32 k) {
    return (struct triple){ v.x * k, v.y * k, v.z * k };
}

[[noinline]] global struct point turn_pair(struct point a, struct point b) {
    return (struct point){ a.x * b.x - a.y * b.y, a.y * b.x + a.x * b.y };
}

[[noinline]] global void backwards(struct row *dst, const struct row *src) {
    const struct row a = *src;
    *dst = (struct row){ a.w, a.z, a.y, a.x };
}

[[noinline]] global void transpose_pair(struct row *dst, const struct row *l, const struct row *r) {
    const struct row a = *l, b = *r;
    *dst = (struct row){ a.x + b.y, a.y + b.x, a.z + b.w, a.w + b.z };
}

[[noinline]] global void row_times_matrix(f32 *d, const f32 *a, const f32 *b) {
    for (i32 c = 0; c < 4; ++c)
        d[c] = ((a[0] * b[c] + a[1] * b[4+c]) + a[2] * b[8+c]) + a[3] * b[12+c];
}

[[noinline, runtime_only]] global void matrix_rows(f32 *d, const f32 *a, const f32 *b) {
    for (uptr r = 0; r < 4; ++r) {
        for (uptr c = 0; c < 4; ++c) {
            f32 s = 0.0f32;
            for (uptr k = 0; k < 4; ++k) s += a[4*r+k] * b[4*k+c];
            d[4*r+c] = s;
        }
    }
}

struct square { u32 stamp; f64 row[4][4]; };

[[noinline, runtime_only]] global void double_rows(struct square *d, const struct square *a, const struct square *b) {
    for (i32 r = 0; r < 4; ++r) for (i32 c = 0; c < 4; ++c) {
        f64 s = 0.0;
        for (i32 k = 0; k < 4; ++k) s += a->row[r][k] * b->row[k][c];
        d->row[r][c] = s;
    }
}

[[noinline, runtime_only]] global void double_vector(f64 *d, const struct square *a, const f64 *x) {
    for (i32 r = 0; r < 4; ++r) {
        f64 s = 0.0;
        for (i32 k = 0; k < 4; ++k) s += a->row[r][k] * x[k];
        d[r] = s;
    }
}

[[noinline, runtime_only]] global void word_rows(u32 *d, const u32 *a, const u32 *b) {
    for (uptr r = 0; r < 4; ++r) for (uptr c = 0; c < 4; ++c) {
        u32 s = 0;
        for (uptr k = 0; k < 4; ++k) s += a[4*r+k] * b[4*k+c];
        d[4*r+c] = s;
    }
}

[[noinline, runtime_only]] global void affine_rows(f32 *d, const f32 *a, const f32 *b) {
    for (uptr r = 0; r < 3; ++r) for (uptr c = 0; c < 4; ++c) {
        f32 s = 0.0f32;
        for (uptr k = 0; k < 3; ++k) s += a[4*r+k] * b[4*k+c];
        if (c == 3) s += a[4*r+3];
        d[4*r+c] = s;
    }
}

[[noinline, runtime_only]] global void matrix_vector(f32 *d, const f32 *a, const f32 *x) {
    for (uptr r = 0; r < 4; ++r) {
        f32 s = 0.0f32;
        for (uptr k = 0; k < 4; ++k) s += a[4*r+k] * x[k];
        d[r] = s;
    }
}

// Include writes that first overlap a source on a later row. Compare
// every element with the result of doing just one row at a time.
static i32 rows_match(uptr dst, uptr left, uptr right) {
    f32 x[48];
    f32 y[48];
    for (uptr i = 0; i < 48; ++i) {
        x[i] = (f32)(i % 7 + 1);
        y[i] = x[i];
    }
    matrix_rows(x + dst, x + left, x + right);
    for (uptr r = 0; r < 4; ++r)
        row_times_matrix(y + dst + 4*r, y + left + 4*r, y + right);
    for (uptr i = 0; i < 48; ++i)
        if (x[i] != y[i]) return 0;
    return 1;
}

[[noinline]] global void gather_four(struct row *d, const f32 *a, const i32 *index) {
    *d = (struct row){ a[index[0]], a[index[1]], a[index[2]], a[index[3]] };
}

[[noinline]] global void every_other(struct row *sum, struct row *d, const struct row *l, const struct row *r) {
    const struct row a = *l, b = *r;
    *sum = (struct row){ a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w };
    *d = (struct row){ a.x, b.x, a.y, b.y };
}

[[noinline]] global void wide_rows(f32 *d, const f32 *input, u32 n) {
    f32 rows[64];
    for (u32 i = 0; i < 64; ++i) rows[i] = input[i] * 2.0f32;
    rows[n & 63] = 1.0f32;
    for (u32 i = 0; i < 64; ++i) d[i] = input[i] * rows[i];
}

[[noinline]] global void flip_rows(struct rows *d, const struct rows *s) {
    const struct rows r = *s;
    *d = (struct rows){ r.h, r.g, r.f, r.e, r.d, r.c, r.b, r.a };
}

[[noinline]] global void shuffle_rows(struct rows *d, const struct rows *s) {
    const struct rows r = *s;
    *d = (struct rows){ r.g, r.c, r.f, r.a, r.h, r.d, r.b, r.e };
}

// Both outputs use the same comparison and products. Preserve NaNs,
// the sign of a selected zero, and the scalar user of one lane.
[[noinline]] global f32 split_rows(struct row *high, struct row *low,
                                   const struct row *source, const struct row *scale) {
    struct row a = *source, b = *scale;
    f32 x = a.x * b.x, y = a.y * b.y, z = a.z * b.z, w = a.w * b.w;
    *high = (struct row){ x >= b.x ? x : b.x, y >= b.y ? y : b.y,
                         z >= b.z ? z : b.z, w >= b.w ? w : b.w };
    *low = (struct row){ x >= b.x ? b.x : x, y >= b.y ? b.y : y,
                        z >= b.z ? b.z : z, w >= b.w ? b.w : w };
    return z;
}

// Adjacent load and store groups can each appear movable on their
// own. Moving both would reverse the dependence at p[0].
[[noinline]] global void crossed(f32 *p, f32 *q, f32 *out_) {
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    p[0] = x + y;
    f32 a = q[4];
    p[1] = y + z;
    f32 b = q[5];
    p[2] = z + w;
    f32 c = q[6];
    p[3] = w + x;
    f32 d = q[7];
    out_[0] = a * a;
    out_[1] = b * b;
    out_[2] = c * c;
    out_[3] = d * d;
}

// Some rows have no backing storage. Widen the reads only on the
// incoming edges where all four original reads executed.
[[noinline]] global void columns(struct row *dst, const struct row *a, const struct row *b,
                                 const struct row *c, const struct row *d) {
    struct row unit = { 0, 0, 1, 0 };
    struct row i = a ? *a : unit;
    struct row j = b ? *b : unit;
    struct row k = c ? *c : unit;
    struct row l = d ? *d : unit;
    dst[0] = (struct row){ i.x, j.x, k.x, l.x };
    dst[1] = (struct row){ i.y, j.y, k.y, l.y };
    dst[2] = (struct row){ i.z, j.z, k.z, l.z };
    dst[3] = (struct row){ i.w, j.w, k.w, l.w };
}

// The two pairs used in the loop are loaded in the outer block.
[[noinline]] global f32 project(const struct point *p, u32 n, const struct point *origin,
                               const struct point *axis) {
    struct point a = *origin, b = *axis;
    f32 best = 1000;
    for (u32 i = 0; i < n; ++i) {
        f32 s = b.x * (p[i].x - a.x) + b.y * (p[i].y - a.y);
        if (s < best) best = s;
    }
    return best;
}

// The update may overlap either input. Do not bring either y read forward.
[[noinline]] global f32 separated(const struct point *p, u32 n, struct point *origin,
                                 struct point *axis, f32 *update) {
    f32 a = origin->x, b = axis->x;
    *update = 8;
    f32 c = origin->y, d = axis->y;
    f32 best = 1000;
    for (u32 i = 0; i < n; ++i) {
        f32 s = b * (p[i].x - a) + d * (p[i].y - c);
        if (s < best) best = s;
    }
    return best;
}

struct sample_row { f32 x, y, z; i32 w; struct row r; };

[[noinline]] global void converted_columns(struct row *dst, const struct sample_row *a,
        const struct sample_row *b, const struct sample_row *c, const struct sample_row *d) {
    struct sample_row unit = { 0, 0, 1, 0, { 0, 0, 1, 0 } };
    struct sample_row i = a ? *a : unit;
    struct sample_row j = b ? *b : unit;
    struct sample_row k = c ? *c : unit;
    struct sample_row l = d ? *d : unit;
    dst[0] = (struct row){ i.x, j.x, k.x, l.x };
    dst[1] = (struct row){ i.y, j.y, k.y, l.y };
    dst[2] = (struct row){ i.z, j.z, k.z, l.z };
    dst[3] = (struct row){ (f32)i.w, (f32)j.w, (f32)k.w, (f32)l.w };
    dst[4] = (struct row){ i.r.x, j.r.x, k.r.x, l.r.x };
    dst[5] = (struct row){ i.r.y, j.r.y, k.r.y, l.r.y };
    dst[6] = (struct row){ i.r.z, j.r.z, k.r.z, l.r.z };
    dst[7] = (struct row){ i.r.w, j.r.w, k.r.w, l.r.w };
}

// The last field is converted as unsigned in just one lane.
[[noinline]] global void mixed_columns(struct row *dst, const struct sample_row *a,
        const struct sample_row *b, const struct sample_row *c, const struct sample_row *d) {
    struct sample_row unit = { 0, 0, 1, 0, { 0, 0, 1, 0 } };
    struct sample_row i = a ? *a : unit;
    struct sample_row j = b ? *b : unit;
    struct sample_row k = c ? *c : unit;
    struct sample_row l = d ? *d : unit;
    dst[0] = (struct row){ i.x, j.x, k.x, l.x };
    dst[1] = (struct row){ i.y, j.y, k.y, l.y };
    dst[2] = (struct row){ i.z, j.z, k.z, l.z };
    dst[3] = (struct row){ (f32)i.w, (f32)j.w, (f32)k.w, (f32)(u32)l.w };
}

// Four independent scalar arguments form the leaves of two rows.
struct pair_rows { struct row a, b; };

static inline struct row square_row(struct row v) {
    return (struct row){ v.x * v.x, v.y * v.y, v.z * v.z, v.w * v.w };
}

// Each row is a temporary after inlining. Read its input in the
// floating bank and send the packed value to its final destination.
[[noinline]] global struct pair_rows square_rows(struct pair_rows p) {
    return (struct pair_rows){ square_row(p.a), square_row(p.b) };
}

[[noinline]] global struct pair_rows shared_rows(struct pair_rows u, struct pair_rows v) {
    struct row a = { u.a.x * v.a.x + u.b.x * v.b.x, u.a.y * v.a.y + u.b.y * v.b.y,
                     u.a.z * v.a.z + u.b.z * v.b.z, u.a.w * v.a.w + u.b.w * v.b.w };
    struct row b = { u.a.x * v.b.x - u.b.x * v.a.x, u.a.y * v.b.y - u.b.y * v.a.y,
                     u.a.z * v.b.z - u.b.z * v.a.z, u.a.w * v.b.w - u.b.w * v.a.w };
    return (struct pair_rows){ a, b };
}

// The two pairs straddle a field that the source never reads.
struct split_rows { struct point left; u32 tag; struct point right; };

[[noinline]] global void square_split(struct row *dst, struct split_rows p) {
    *dst = (struct row){ p.left.x * p.left.x, p.left.y * p.left.y,
                         p.right.x * p.right.x, p.right.y * p.right.y };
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
    struct triple v = scale_three((struct triple){ 1, 2, 3 }, -2);
    if (v.x != -2 || v.y != -4 || v.z != -6) return 12;
    struct point p = turn_pair((struct point){ 3, 2 }, (struct point){ 5, -7 });
    if (p.x != 29 || p.y != -11) return 13;
    backwards(&b, &b);
    if (b.x != 1 || b.w != 1) return 14;
    a = (struct row){ 1, 2, 4, 8 };
    backwards(&a, &a);
    if (a.x != 8 || a.y != 4 || a.z != 2 || a.w != 1) return 15;
    transpose_pair(&a, &a, &a);
    if (a.x != 12 || a.y != 12 || a.z != 3 || a.w != 3) return 16;
    f32 matrix[16] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    f32 input[4] = { 1, 2, 3, 4 }, output[4];
    row_times_matrix(output, input, matrix);
    if (output[0] != 10 || output[3] != 10) return 17;
    // Each store changes the dot product in the following column.
    row_times_matrix(input, input, matrix);
    if (input[0] != 10 || input[1] != 19 || input[2] != 36 || input[3] != 69) return 18;
    row_times_matrix(matrix + 1, output, matrix);
    if (matrix[1] != 40 || matrix[2] != 430 || matrix[3] != 4330 || matrix[4] != 43330) return 19;
    i32 index[4] = { 3, 0, 2, 3 };
    gather_four(&a, input, index);
    if (a.x != 69 || a.y != 10 || a.z != 36 || a.w != 69) return 20;
    b = (struct row){ 2, 4, 8, 16 };
    every_other(&a, &b, &a, &b);
    if (a.x != 138 || a.w != 1104 || b.x != 69 || b.y != 2 || b.z != 10 || b.w != 4) return 21;
    flip_rows(&wide, &wide);
    if (wide.a != -16 || wide.d != -10 || wide.e != -8 || wide.h != -2) return 22;
    shuffle_rows(&wide, &wide);
    if (wide.a != -4 || wide.b != -12 || wide.c != -6 || wide.d != -16 ||
        wide.e != -2 || wide.f != -10 || wide.g != -14 || wide.h != -8) return 23;
    union bits { f32 f; u32 u; };
    union bits nan_value;
    nan_value.u = 0x7fc00001;
    struct row hi = { 2, -1, 4, nan_value.f }, lo = { 3, 0, -2, 5 };
    if (split_rows(&hi, &lo, &hi, &lo) != -8) return 24;
    union bits zero;
    zero.f = hi.y;
    if (hi.x != 6 || zero.u != 0x80000000 || hi.z != -2 || hi.w != 5) return 25;
    if (lo.x != 3 || lo.y != 0 || lo.z != -8 || lo.w == lo.w) return 26;
    f32 data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    crossed(data + 4, data, output);
    if (output[0] != 9 || output[1] != 25 || output[2] != 49 || output[3] != 25) return 27;
    struct row grid[4] = { { 2, 3, 4, 5 }, { 6, 7, 8, 9 }, { 10, 11, 12, 13 }, { 14, 15, 16, 17 } };
    columns(grid, &grid[1], 0, &grid[3], 0);
    if (grid[0].x != 6 || grid[0].y != 0 || grid[0].z != 14 || grid[0].w != 0) return 28;
    if (grid[2].x != 8 || grid[2].y != 1 || grid[2].z != 16 || grid[2].w != 1) return 29;
    if (grid[1].z != 15 || grid[3].x != 9 || grid[3].z != 17 || grid[3].w != 0) return 30;
    const struct row source[4] = { { 2, 3, 4, 5 }, { 6, 7, 8, 9 }, { 10, 11, 12, 13 }, { 14, 15, 16, 17 } };
    for (u32 mask = 0; mask < 16; ++mask) {
        columns(grid, mask & 1 ? source : 0, mask & 2 ? source + 1 : 0,
                mask & 4 ? source + 2 : 0, mask & 8 ? source + 3 : 0);
        for (u32 i = 0; i < 4; ++i) {
            f32 fallback = i == 2 ? 1.0f32 : 0.0f32;
            if (grid[i].x != (mask & 1 ? (f32)(2 + i) : fallback)) return 31;
            if (grid[i].y != (mask & 2 ? (f32)(6 + i) : fallback)) return 32;
            if (grid[i].z != (mask & 4 ? (f32)(10 + i) : fallback)) return 33;
            if (grid[i].w != (mask & 8 ? (f32)(14 + i) : fallback)) return 34;
        }
    }
    struct point ps[2] = { { 1, 2 }, { 4, 5 } };
    struct point origin = { 2, 3 }, axis = { 4, 5 };
    if (project(ps, 2, &origin, &axis) != -9 || project(ps, 0, &origin, &axis) != 1000) return 55;
    if (separated(ps, 2, &origin, &axis, &origin.y) != -34) return 56;
    origin.y = 3;
    if (separated(ps, 2, &origin, &axis, &axis.y) != -12) return 57;
    struct row transposed[8];
    struct sample_row left = { 2, 3, 4, -42, { 5, 6, 7, 8 } };
    struct sample_row right = { 9, 10, 11, 16777217, { 12, 13, 14, 15 } };
    converted_columns(transposed, &left, 0, &right, &left);
    if (transposed[0].z != 9 || transposed[2].y != 1 || transposed[3].x != -42 ||
        transposed[3].y != 0 || transposed[3].z != 16777216 || transposed[3].w != -42) return 52;
    if (transposed[4].w != 5 || transposed[6].y != 1 || transposed[7].z != 15) return 53;
    mixed_columns(transposed, &left, &right, 0, &left);
    if (transposed[3].x != -42 || transposed[3].w != 4294967296.0f32) return 54;
    struct pair_rows pair = shared_rows((struct pair_rows){ source[0], source[1] },
                                        (struct pair_rows){ source[2], source[3] });
    if (pair.a.x != 104 || pair.a.y != 138 || pair.a.z != 176 || pair.a.w != 218) return 35;
    if (pair.b.x != -32 || pair.b.y != -32 || pair.b.z != -32 || pair.b.w != -32) return 36;
    struct row split;
    square_split(&split, (struct split_rows){ { -2, 3 }, 99, { -4, 5 } });
    if (split.x != 4 || split.y != 9 || split.z != 16 || split.w != 25) return 51;
    pair = square_rows((struct pair_rows){ source[0], source[1] });
    if (pair.a.x != 4 || pair.a.y != 9 || pair.a.z != 16 || pair.a.w != 25) return 40;
    if (pair.b.x != 36 || pair.b.y != 49 || pair.b.z != 64 || pair.b.w != 81) return 41;
    if (!rows_match(0, 16, 32) || !rows_match(32, 16, 0)) return 37;
    if (!rows_match(8, 32, 16) || !rows_match(4, 0, 32)) return 38;
    if (!rows_match(0, 0, 16) || !rows_match(19, 0, 16)) return 39;
    struct square l, h, squares;
    u32 ints[16], dst[16];
    for (i32 i = 0; i < 4; ++i) for (i32 j = 0; j < 4; ++j) {
        l.row[i][j] = (f64)(i + j);
        h.row[i][j] = (f64)(i == j ? 1 : 0);
        ints[4*i+j] = (u32)(i + j);
    }
    double_rows(&squares, &l, &h);
    word_rows(dst, ints, ints);
    if (squares.row[0][2] != 2 || squares.row[3][0] != 3 || squares.row[3][3] != 6) return 40;
    if (dst[0] != 14 || dst[1] != 20 || dst[15] != 86) return 41;
    f32 lhs[16] = { 67108864, 1, -67108864, 2, 1, 2, 3, 4, 6, 7, 8, 9, 0, 0, 0, 0 };
    f32 rhs[16], res[16];
    for (i32 i = 0; i < 16; ++i) rhs[i] = 1;
    matrix_vector(res, lhs, rhs);
    if (res[0] != 2 || res[1] != 10 || res[2] != 30 || res[3] != 0) return 42;
    affine_rows(res, lhs, rhs);
    if (res[2] != 0 || res[3] != 2 || res[5] != 6 || res[7] != 10 || res[11] != 30) return 43;
    for (i32 i = 0; i < 16; ++i) lhs[i] = -0.0f32;
    matrix_rows(res, lhs, rhs);
    zero.f = res[0];
    if (zero.u != 0) return 44;
    f64 column[4] = { 1, 3, 5, 7 };
    double_vector(column, &l, column);
    if (column[0] != 34 || column[1] != 83) return 45;
    double_vector(column, &l, h.row[2]);
    if (column[0] != 2 || column[1] != 3 || column[2] != 4 || column[3] != 5) return 46;
    return 0;
}

global i32 test_main() { return test_entry(); }
