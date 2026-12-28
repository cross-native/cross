// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records that calls take from memory, from parameters and from other calls,
// and leave in memory or return.
struct quad { f32 x, y, z, w; };
struct vector { f32 x, y, z; };
struct pair { u64 a, b; };
struct mixed { u32 id; f32 value; u16 flags; u8 kind; };
struct odd { u8 bytes[7]; };
struct large { u64 v[6]; };

[[noinline]] global struct quad scale(struct quad a, f32 s) {
    return (struct quad){ a.x * s, a.y * s, a.z * s, a.w * s };
}

[[noinline]] global struct vector add(struct vector a, struct vector b) {
    return (struct vector){ a.x + b.x, a.y + b.y, a.z + b.z };
}

[[noinline]] global struct pair swap(struct pair a) { return (struct pair){ a.b, a.a }; }

[[noinline]] global struct mixed next(struct mixed a) {
    a.id++;
    a.value *= 2;
    a.kind ^= 3;
    return a;
}

[[noinline]] global struct odd rotate(struct odd a) {
    const u8 first = a.bytes[0];
    for (u32 i = 0; i < 6; ++i) a.bytes[i] = a.bytes[i + 1];
    a.bytes[6] = first;
    return a;
}

[[noinline]] global struct large bump(struct large a, u64 n) {
    a.v[5] += n;
    return a;
}

[[noinline]] global void memory_quad(struct quad *r, const struct quad *p, f32 s) { *r = scale(*p, s); }

[[noinline]] global void memory_vector(struct vector *r, const struct vector *p) { *r = add(*p, p[1]); }

[[noinline]] global void memory_pair(struct pair *r, const struct pair *p) { *r = swap(*p); }

[[noinline]] global void memory_mixed(struct mixed *r, const struct mixed *p) { *r = next(*p); }

[[noinline]] global void memory_odd(struct odd *r, const struct odd *p) { *r = rotate(*p); }

[[noinline]] global void memory_large(struct large *r, const struct large *p, u64 n) { *r = bump(*p, n); }

// Both stores take the one result.
[[noinline]] global f32 twice_stored(struct quad *r, struct quad a) {
    const struct quad b = scale(a, 2);
    r[0] = b;
    r[1] = b;
    return b.w;
}

[[noinline]] global struct quad pass_on(struct quad a, f32 s) { return scale(a, s); }

[[noinline]] global struct quad pass_twice(struct quad a, f32 s) { return scale(scale(a, s), s); }

[[noinline]] global struct quad same(struct quad a) { return a; }

[[noinline]] global struct quad second(struct quad a, struct quad b) { return b; }

[[noinline]] global void keep(struct quad *r, struct quad a, struct quad b) {
    r[0] = b;
    r[1] = a;
}

[[noinline]] global struct pair choose(struct pair a, const struct pair *p, u32 k) {
    if (k > 1) return swap(a);
    return k ? *p : a;
}

// The parameter changes between the calls.
[[noinline]] global struct quad changing(struct quad a, f32 s, struct quad *r) {
    r[0] = scale(a, s);
    a.y = s;
    r[1] = scale(a, s);
    return a;
}

// A hidden result cannot be shared with any address the producer can
// reach. Read the old first word after filling the new record.
static const u64 *remembered;

[[noinline]] static void remember(const u64 *p) { remembered = p; }
[[noinline]] static u64 observe(const u64 *p) { return *p; }

[[noinline]] static struct large fresh(u64 x) {
    return (struct large){ { x, x + 1, x + 2, x + 3, x + 4, x + 5 } };
}

[[noinline]] static struct large through_argument(u64 x, const u64 *old) {
    struct large r = fresh(x);
    r.v[5] = observe(old);
    return r;
}

[[noinline]] static struct large through_saved(u64 x) {
    struct large r = fresh(x);
    r.v[5] = observe(remembered);
    return r;
}

[[noinline]] static struct large through_cell(inout u64 old) {
    struct large r = fresh(71);
    r.v[5] = old;
    old = 99;
    return r;
}

// Only the call after the producer sees the local. The next iteration
// is safe too since observe does not retain the address.
[[noinline]] global u64 borrowed_result(u64 n) {
    u64 sum = 0;
    for (u64 i = 0; i < n; ++i) {
        struct large r = fresh(i);
        sum += observe(&r.v[1]);
    }
    return sum;
}

[[noinline]] static u64 reuse_result(u64 n) {
    u64 first = 3;
    remember(&first);
    struct large r;
    u64 sum = 0;
    for (u64 i = 0; i < n; ++i) {
        r = through_saved(10 + i);
        sum += r.v[5];
        remember(&r.v[0]);
    }
    return sum;
}

[[noinline]] static u64 overlapping_result(u32 choose_old) {
    struct large r = fresh(21);
    const u64 another = 58;
    const u64 *p = choose_old ? &r.v[0] : &another;
    r = through_argument(41, p);
    return r.v[5];
}

// Lowering a by-value argument to a memory read must not turn it
// into an alias of the newly selected result slot.
[[noinline]] static u64 copied_argument(u32 same_slot) {
    struct large r = fresh(17);
    struct large other = fresh(23);
    const struct large *p = same_slot ? &r : &other;
    r = bump(*p, 3);
    return observe(&r.v[0]) + r.v[5];
}

global i32 test_entry() {
    struct quad q = { 1, 2, 3, 4 }, r[2];
    memory_quad(&q, &q, 2);
    if (q.x != 2 || q.y != 4 || q.z != 6 || q.w != 8) return 1;
    struct vector v[3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 } };
    memory_vector(&v[1], v);
    if (v[1].x != 5 || v[1].y != 7 || v[1].z != 9 || v[2].x != 7 || v[0].z != 3) return 2;
    struct pair p = { 5, 6 }, o;
    memory_pair(&o, &p);
    if (o.a != 6 || o.b != 5) return 3;
    struct mixed m[2] = { { 7, 1.5f32, 9, 2 }, { 1, 2, 3, 4 } };
    memory_mixed(&m[1], &m[0]);
    if (m[1].id != 8 || m[1].value != 3 || m[1].flags != 9 || m[1].kind != 1) return 4;
    struct odd b[3] = { { { 9, 9, 9, 9, 9, 9, 9 } }, { { 1, 2, 3, 4, 5, 6, 7 } }, { { 8, 8, 8, 8, 8, 8, 8 } } };
    memory_odd(&b[1], &b[1]);
    for (u32 i = 0; i < 7; ++i)
        if (b[1].bytes[i] != (i == 6 ? 1 : i + 2) || b[0].bytes[i] != 9 || b[2].bytes[i] != 8) return 5;
    struct large l = { { 1, 2, 3, 4, 5, 6 } }, n;
    memory_large(&n, &l, 4);
    if (n.v[0] != 1 || n.v[5] != 10 || l.v[5] != 6) return 6;
    if (twice_stored(r, q) != 16 || r[0].y != 8 || r[1].x != 4 || r[1].w != 16) return 7;
    if (pass_on(q, 3).z != 18 || pass_twice(q, 3).x != 18 || same(q).w != 8) return 8;
    if (second(q, r[0]).x != 4 || q.x != 2) return 9;
    keep(r, q, (struct quad){ 9, 8, 7, 6 });
    if (r[0].x != 9 || r[0].w != 6 || r[1].x != 2 || r[1].w != 8) return 10;
    if (choose(p, &o, 0).a != 5 || choose(p, &o, 1).a != 6 || choose(p, &o, 2).b != 5) return 11;
    if (changing(q, 2, r).y != 2 || r[0].y != 8 || r[1].y != 4 || r[1].w != 16) return 12;
    if (borrowed_result(4) != 10) return 13;
    if (overlapping_result(0) != 58 || overlapping_result(1) != 21) return 14;
    if (reuse_result(3) != 24) return 15;
    n = through_argument(38, &n.v[0]);
    if (n.v[5] != 1) return 16;
    n = through_cell(n.v[0]);
    if (n.v[0] != 71 || n.v[5] != 38) return 17;
    if (copied_argument(0) != 54 || copied_argument(1) != 42) return 18;
    return 0;
}

global i32 test_main() { return test_entry(); }
