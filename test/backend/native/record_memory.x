// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "record_boundaries.x"

struct pair_f64 { f64 a, b; };
typedef struct pair_f64 bytes_f64 [[aligned(1)]];
struct frame_f64 { u8 head; bytes_f64 pair; };

[[noinline]] global f64 difference(struct pair_f64 p) { return p.a - p.b; }
[[noinline]] global struct pair_f64 get_pair(const struct frame_f64 *p) { return p->pair; }
[[noinline]] global f64 give_pair(const struct frame_f64 *p) { return difference(p->pair); }

struct point { f32 x, y; };
struct tagged { u32 tag; struct point p; };

[[noinline]] global struct point load_point(const struct tagged *t) { return t->p; }
[[noinline]] global void store_point(struct tagged *t, struct point p) { t->p = p; }
[[noinline]] global void store_fields(volatile struct tagged *t, f32 x, f32 y) {
    t->p.x = x;
    t->p.y = y;
}

global i32 record_memory_entry() {
    struct tagged t = { 4u32, { 2.25f32, -7.5f32 } };
    struct point p = load_point(&t);
    store_point(&t, (struct point){ p.y, p.x });
    if (t.p.x != -7.5f32 || t.p.y != 2.25f32 || t.tag != 4u32) return 93;
    store_fields(&t, p.x, p.y);
    if (t.p.x != 2.25f32 || t.p.y != -7.5f32) return 94;
    struct frame_f64 f = { 7u8, { 3.75f64, -2.5f64 } };
    struct pair_f64 result = get_pair(&f);
    if (result.a != 3.75f64 || result.b != -2.5f64) return 91;
    if (give_pair(&f) != 6.25f64 || f.head != 7u8) return 92;
    return record_boundaries_entry();
}
