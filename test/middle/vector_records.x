// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records whose members are vectors: kept in values of their own, copied in
// parts, joined, passed through inlined functions and calls, and changed by
// lane. Each kernel has a twin that works on the lanes in memory.
typedef i16 short8 [[ext_vector_type(8)]];
typedef i32 int4 [[ext_vector_type(4)]];
typedef u32 word4 [[ext_vector_type(4)]];
typedef f32 float4 [[ext_vector_type(4)]];
typedef f32 float3 [[ext_vector_type(3)]];
typedef f32 float2 [[ext_vector_type(2)]];

struct pair { short8 hi, lo; };
struct body { float4 pos, vel; f32 mass; i32 id; };
struct small { float2 a, b; };
struct odd { float3 a, b; u32 n; };
struct matrix { int4 row[4]; };
struct tree { u32 tag; struct pair left; struct small mid; };
union view { int4 i; word4 u; };
typedef struct pair loose_pair [[aligned(2)]];

static i32 failures;
static u32 calls;
[[noinline]] static void touch(void) { calls += 1; }

static void same(const void *a, const void *b, u32 bytes) {
    const u8 *x = a, *y = b;
    for (u32 i = 0; i < bytes; ++i) failures += x[i] != y[i];
}

// A recurrence through a function that takes and returns the record.
[[always_inline]] static inline struct pair step(struct pair v, short8 rate) {
    struct pair r;
    r.lo = v.lo + rate;
    r.hi = (v.hi ^ v.lo) - rate;
    return r;
}

[[noinline]] static void recur(short8 *to, struct pair *v, const short8 *rate, i32 n) {
    struct pair x = *v;
    const short8 r = *rate;
    do {
        *to++ = x.hi;
        x = step(x, r);
    } while (--n != 0);
    *v = x;
}

[[noinline]] static void recur_lanes(i16 *to, i16 *v, const i16 *rate, i32 n) {
    for (i32 i = 0; i < n; ++i)
        for (i32 j = 0; j < 8; ++j) {
            const i16 hi = v[j], lo = v[8 + j];
            to[8 * i + j] = hi;
            v[8 + j] = (i16)(lo + rate[j]);
            v[j] = (i16)((hi ^ lo) - rate[j]);
        }
}

// Vectors beside scalars, a lane replaced by a constant index and one read by
// a variable index, and members that only pass through.
[[noinline]] static f32 move(struct body *b, f32 dt, i32 lane) {
    struct body t = *b;
    t.pos += t.vel * dt;
    t.pos[2] = t.mass;
    t.id += 1;
    const f32 sum = t.pos[0] + t.vel[3];
    if (lane & 4) t.vel[lane & 3] = sum;
    *b = t;
    return sum + t.pos[3];
}

[[noinline]] static f32 move_lanes(f32 *b, f32 dt, i32 lane) {
    for (i32 j = 0; j < 4; ++j) b[j] += b[4 + j] * dt;
    b[2] = b[8];
    *(i32 *)&b[9] += 1;
    const f32 sum = b[0] + b[7];
    if (lane & 4) b[4 + (lane & 3)] = sum;
    return sum + b[3];
}

// Halves of a doubleword, a vector with padding, and rows by constant index.
[[noinline]] static struct small turn(struct small v, i32 n) {
    while (n--) {
        struct small w = {.a = v.b - v.a, .b = v.a};
        v = w;
    }
    return v;
}

[[noinline]] static void mix(struct odd *o, const struct odd *p, const struct odd *q, i32 take) {
    struct odd t;
    if (take) t = *p;
    else t = *q;
    t.a += t.b;
    t.b[1] = 5;
    t.n ^= 3;
    *o = t;
}

[[noinline]] static void rotate(struct matrix *o, const struct matrix *p) {
    struct matrix m = *p;
    const int4 first = m.row[0];
    m.row[0] = m.row[1] + m.row[2];
    m.row[3] = first;
    *o = m;
}

// A record inside another, moved by itself.
[[noinline]] static void graft(struct tree *t, const struct pair *from) {
    struct tree local = *t;
    struct pair old = local.left;
    local.left = *from;
    local.left.hi += old.lo;
    local.mid.b = local.mid.a;
    local.tag = (u32)(local.left.hi[1] + old.hi[6]);
    *t = local;
}

// Fills, whole and in part.
[[noinline]] static void clear(struct body *b, const float4 *step, i32 n) {
    struct body t = {};
    float4 v = *step;
    do {
        t.vel += v;
        if (n == 2) t = (struct body){.pos = t.vel};
    } while (--n);
    *b = t;
}

// Two types for one vector, and a record that lives across calls.
[[noinline]] static i32 views(union view v) {
    v.i = -v.i;
    v.u >>= 28;
    return v.i[0] + 2 * v.i[1] + 4 * v.i[2] + 8 * v.i[3];
}

[[noinline]] static struct pair between(struct pair v, const short8 *x) {
    v.hi += *x;
    touch();
    struct pair r = v;
    r.lo = v.hi - r.lo;
    touch();
    r.hi[7] = (i16)calls;
    return r;
}

// Copies in memory: in order, one over its neighbour, and misaligned ones.
[[noinline]] static void shift_down(struct pair *p, i32 n) {
    for (i32 i = 0; i < n; ++i) p[i] = p[i + 1];
}
[[noinline]] static void copy_loose(loose_pair *to, const loose_pair *from) { *to = *from; }
[[noinline]] static void exchange(struct body *a, struct body *b) {
    const struct body t = *a;
    *a = *b;
    *b = t;
}

static i16 shorts[2][48];

global i32 test_main() {
    for (i32 i = 0; i < 48; ++i) shorts[0][i] = shorts[1][i] = (i16)(i * 7919 + 77);
    short8 to[6];
    i16 to_lanes[48];
    struct pair p;
    short8 rate;
    $::memcpy(&p, &shorts[0][0], 32);
    $::memcpy(&rate, &shorts[0][32], 16);
    recur(to, &p, &rate, 6);
    recur_lanes(to_lanes, shorts[1], &shorts[0][32], 6);
    same(to, to_lanes, 96);
    same(&p, shorts[1], 32);

    for (i32 lane = 0; lane < 8; ++lane) {
        struct body b = {{1, 2, 3, 4}, {5, 6, 7, 8}, 9, lane};
        struct { f32 lanes[9]; i32 id; } twin = {{1, 2, 3, 4, 5, 6, 7, 8, 9}, lane};
        if (move(&b, 2, lane) != move_lanes(twin.lanes, 2, lane)) return 1;
        same(&b, &twin, 40);
    }

    const struct small s = turn((struct small){{1, 2}, {5, -3}}, 5);
    if (s.a[0] != 17 || s.a[1] != -31 || s.b[0] != -10 || s.b[1] != 19) return 2;

    const struct odd p3 = {{1, 2, 3}, {4, 5, 6}, 7}, q3 = {{-1, -2, -3}, {8, 9, 10}, 8};
    struct odd o3;
    mix(&o3, &p3, &q3, 1);
    if (o3.a[0] != 5 || o3.a[2] != 9 || o3.b[0] != 4 || o3.b[1] != 5 || o3.n != 4) return 3;
    mix(&o3, &p3, &q3, 0);
    if (o3.a[0] != 7 || o3.a[2] != 7 || o3.b[2] != 10 || o3.b[1] != 5 || o3.n != 11) return 4;

    struct matrix m = {{{1, 2, 3, 4}, {10, 20, 30, 40}, {5, 6, 7, 8}, {9, 9, 9, 9}}};
    rotate(&m, &m);
    for (i32 i = 0; i < 4; ++i)
        if (m.row[0][i] != 15 + 11 * i || m.row[1][i] != 10 * i + 10 || m.row[2][i] != 5 + i || m.row[3][i] != 1 + i)
            return 5;

    struct tree t = {1, {1, 2}, {{3, 4}, {5, 6}}};
    const struct pair from = {{10, 11, 12, 13, 14, 15, 16, 17}, 20};
    graft(&t, &from);
    if (t.left.hi[0] != 12 || t.left.hi[7] != 19 || t.left.lo[3] != 20 || t.tag != 14) return 6;
    if (t.mid.b[0] != 3 || t.mid.b[1] != 4 || t.mid.a[1] != 4) return 7;

    struct body c = {1, 1, 1, 1};
    const float4 step = {1, 2, 3, 4};
    clear(&c, &step, 3);
    if (c.pos[0] != 2 || c.pos[3] != 8 || c.vel[0] != 1 || c.vel[3] != 4 || c.mass != 0 || c.id != 0) return 8;

    if (views((union view){.i = {1, -1, 0, 0x7fffffff}}) != 15 + 8 * 8) return 9;
    const short8 four = 4;
    const struct pair r = between((struct pair){{1, 2, 3, 4, 5, 6, 7, 8}, 3}, &four);
    if (r.hi[0] != 5 || r.hi[6] != 11 || r.hi[7] != 2 || r.lo[0] != 2 || r.lo[7] != 9) return 10;

    struct pair row[4];
    for (i32 i = 0; i < 4; ++i) row[i] = (struct pair){(i16)i, (i16)(10 * i)};
    shift_down(row, 3);
    for (i32 i = 0; i < 3; ++i)
        if (row[i].hi[i] != i + 1 || row[i].lo[7 - i] != 10 * i + 10) return 11;
    for (i32 i = 0; i < 8; ++i) {
        for (i32 j = 0; j < 48; ++j) shorts[1][j] = -1;
        copy_loose((loose_pair *)&shorts[1][i], (const loose_pair *)&shorts[0][9 - i]);
        for (i32 j = 0; j < 48; ++j)
            if (shorts[1][j] != (j < i || j >= i + 16 ? -1 : shorts[0][9 - i + j - i])) return 12;
    }
    struct body x = {1, 2, 3, 4}, y = {5, 6, 7, 8};
    exchange(&x, &y);
    if (x.pos[3] != 5 || x.vel[0] != 6 || x.id != 8 || y.pos[0] != 1 || y.vel[3] != 2 || y.mass != 3) return 13;
    return failures;
}

global i32 test_entry() { return test_main(); }
