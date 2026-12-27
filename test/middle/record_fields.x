// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Local copies of records of which single fields are read or written.
struct quad { f32 x, y, z, w; };
struct vector { f32 x, y, z; };
struct body { struct vector at; f32 mass; u32 id; u16 kind; u8 tag[2]; };
struct array { f32 v[4]; u32 id; u8 tag[4]; };
struct mixed { u8 a; u32 b; u8 c; f64 d; u16 e; };
struct view { union { f32 f[2]; u64 bits; u8 bytes[8]; }; u32 id; };
struct wide { u64 a; f32 b; u32 c; };
struct loose [[packed]] { u8 a; f32 b; u32 c; f32 d; u8 e; };

[[noinline]] global void multiply_fields(struct quad *r, const struct quad *a, const struct quad *b) {
    struct quad x = *a, y = *b, z;
    z.x = x.x * y.x;
    z.y = x.y * y.y;
    z.z = x.z * y.z;
    z.w = x.w * y.w;
    *r = z;
}

[[noinline]] global f32 dot_fields(const struct body *a, const struct body *b) {
    struct vector x = a->at, y = b->at;
    return x.x * y.x + x.y * y.y + x.z * y.z;
}

[[noinline]] global void edit_fields(struct body *r, const struct body *p, f32 step) {
    struct body t = *p;
    t.at.y += step;
    t.id += 3;
    *r = t;
}

[[noinline]] global void element_fields(struct array *r, const struct array *p) {
    struct array t = *p;
    t.v[1] = t.v[0];
    t.tag[2] = 9;
    *r = t;
}

[[noinline]] global u32 mixed_fields(struct mixed *r, const struct mixed *p) {
    struct mixed t = *p, u = t;
    u.b += t.a;
    u.d *= 2;
    *r = u;
    return t.b + u.c + t.e;
}

// Fields that overlap leave the copy whole.
[[noinline]] global u64 views(struct view *r, const struct view *p) {
    struct view t = *p;
    t.bits ^= 0x8000000000000000u64;
    t.f[0] += 1;
    t.bytes[3] ^= 1;
    *r = t;
    return t.bits + t.id;
}

[[noinline]] global void exchange_fields(struct quad *a, struct quad *b) {
    struct quad t = *a;
    *a = *b;
    *b = t;
    a->x += t.x;
}

[[noinline]] global f32 carried_fields(const struct quad *p, u32 n) {
    struct quad sum = p[0], last = p[0];
    for (u32 i = 1; i < n; ++i) {
        struct quad t = p[i];
        if (t.w > last.w) last = t;
        sum.x += t.x;
        sum.z -= last.y;
        struct quad u = sum;
        sum = u;
    }
    return sum.x + sum.y * sum.z + last.w;
}

[[noinline]] global void loose_fields(struct loose *r, const struct loose *p) {
    struct loose t = *p;
    t.d = t.b;
    t.c ^= t.a;
    *r = t;
}

[[noinline]] global struct wide choose_fields(const struct wide *p, const struct wide *q, u32 k) {
    struct wide t = k ? *p : *q;
    t.c += k;
    return t;
}

[[noinline]] global u32 volatile_fields(volatile struct wide *p) {
    volatile struct wide t = *p;
    t.c += 2;
    *p = t;
    return t.c;
}

global i32 test_entry() {
    struct quad a = { 1, 2, 3, 4 }, b = { 5, 6, 7, 8 }, c;
    multiply_fields(&c, &a, &b);
    if (c.x != 5 || c.y != 12 || c.z != 21 || c.w != 32) return 1;
    multiply_fields(&a, &a, &a);
    if (a.x != 1 || a.y != 4 || a.z != 9 || a.w != 16) return 2;
    struct body body = { { 1, 2, 3 }, 4, 5, 6, { 7, 8 } }, moved;
    if (dot_fields(&body, &body) != 14) return 3;
    edit_fields(&moved, &body, 0.5f32);
    if (moved.at.x != 1 || moved.at.y != 2.5f32 || moved.at.z != 3 || moved.mass != 4) return 4;
    if (moved.id != 8 || moved.kind != 6 || moved.tag[0] != 7 || moved.tag[1] != 8) return 5;
    struct array array = { { 1, 2, 3, 4 }, 5, { 6, 7, 8, 1 } };
    element_fields(&array, &array);
    if (array.v[0] != 1 || array.v[1] != 1 || array.v[2] != 3 || array.v[3] != 4) return 6;
    if (array.id != 5 || array.tag[1] != 7 || array.tag[2] != 9 || array.tag[3] != 1) return 7;
    struct mixed mixed = { 1, 2, 3, 4.5, 6 }, changed;
    if (mixed_fields(&changed, &mixed) != 11) return 8;
    if (changed.a != 1 || changed.b != 3 || changed.c != 3 || changed.d != 9 || changed.e != 6) return 9;
    struct view view, viewed;
    view.f[0] = 2;
    view.f[1] = 3;
    view.id = 4;
    const u64 bits = views(&viewed, &view);
    if (bits != viewed.bits + 4 || viewed.id != 4) return 10;
    viewed.bytes[3] ^= 1;
    viewed.bits ^= 0x8000000000000000u64;
    if (viewed.f[1] != 3 && viewed.f[0] != 3) return 11;
    exchange_fields(&b, &c);
    if (b.x != 10 || b.w != 32 || c.x != 5 || c.y != 6 || c.w != 8) return 12;
    struct quad rows[4] = { { 1, 2, 3, 4 }, { 5, 6, 7, 3 }, { 8, 9, 1, 9 }, { 2, 3, 4, 5 } };
    if (carried_fields(rows, 4) != 16 + 2 * (3 - 2 - 9 - 9) + 9) return 13;
    struct loose loose[2] = { { 1, 2, 3, 4, 5 }, { 6, 7, 8, 9, 10 } };
    loose_fields(&loose[0], &loose[1]);
    if (loose[0].a != 6 || loose[0].b != 7 || loose[0].c != 14 || loose[0].d != 7 || loose[0].e != 10) return 14;
    struct wide p = { 1, 2, 3 }, q = { 4, 5, 6 };
    if (choose_fields(&p, &q, 2).c != 5 || choose_fields(&p, &q, 0).a != 4) return 15;
    if (volatile_fields(&p) != 5 || p.a != 1 || p.b != 2 || p.c != 5) return 16;
    return 0;
}

global i32 test_main() { return test_entry(); }
