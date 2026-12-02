// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads and stores of adjacent fields, which ldp, ldpsw, and stp may join,
// of general and SIMD and floating-point registers of each width; zeros;
// accesses that a store between may alias, or a load that replaces its
// base; volatile accesses; base updates before and after accesses, which
// may become writeback; and copies of records of several sizes and
// alignments. test_main returns 0, or the number of the failed check.

typedef u32 u32x4 [[vector_size(16)]];

volatile u64 zero = 0u64;

struct words { u32 a; u32 b; u32 c; u32 d; };
struct wide { u64 a; u64 b; u64 c; u64 d; };
struct signs { i32 a; i32 b; };
struct singles { f32 a; f32 b; f32 c; f32 d; };
struct doubles { f64 a; f64 b; };
struct quads { u32x4 a; u32x4 b; };
struct node { struct node *next; u64 value; };

[[noinline]] static u32 load_words(in const struct words *p) {
    return p->a * 3u32 + p->b * 5u32 + p->c * 7u32 + p->d * 11u32;
}

[[noinline]] static i64 load_signs(in const struct signs *p) {
    return (i64)p->a * 3i64 - (i64)p->b;
}

[[noinline]] static u64 load_wide(in const struct wide *p) {
    return (p->a ^ p->b) + (p->c - p->d);
}

[[noinline]] static f32 load_singles(in const struct singles *p) {
    return p->a * p->b + p->c * p->d;
}

[[noinline]] static f64 load_doubles(in const struct doubles *p) {
    return p->a / p->b;
}

[[noinline]] static u32x4 load_quads(in const struct quads *p) {
    return p->a ^ p->b;
}

[[noinline]] static void store_words(in struct words *p, in u32 x) {
    p->a = x;
    p->b = x + 1u32;
    p->c = x * 2u32;
    p->d = x * 3u32;
}

[[noinline]] static void store_wide(in struct wide *p, in u64 x, in u64 y) {
    p->a = x;
    p->b = y;
    p->c = x + y;
    p->d = x - y;
}

[[noinline]] static void store_doubles(in struct doubles *p, in f64 x) {
    p->a = x;
    p->b = x * 2.0;
}

[[noinline]] static void store_quads(in struct quads *p, in u32x4 x) {
    p->a = x;
    p->b = x + x;
}

[[noinline]] static void clear_wide(in struct wide *p) {
    p->a = 0u64;
    p->b = 0u64;
    p->c = 0u64;
    p->d = 0u64;
}

[[noinline]] static void clear_words(in struct words *p) {
    p->a = 0u32;
    p->b = 0u32;
}

// Stores to adjacent places, the middle one last.
[[noinline]] static void scatter(in u64 *p, in u64 a, in u64 b, in u64 c) {
    p[0] = a;
    p[2] = c;
    p[1] = b;
}

// The store may write the second word, so the loads stay apart.
[[noinline]] static u64 load_store_load(in u64 *p, in u64 *q, in u64 x) {
    const u64 first = p[0];
    q[0] = x;
    return first * 1000u64 + p[1];
}

// Each load replaces the base of the next.
[[noinline]] static u64 chase(in const struct node *n, in u32 steps) {
    u64 sum = 0u64;
    const struct node *at = n;
    for (u32 k = 0u32; k < steps; ++k) {
        sum = sum * 31u64 + at->value;
        at = at->next;
    }
    return sum;
}

[[noinline]] static u64 load_volatile(in volatile u64 *p) {
    return p[0] * 7u64 + p[1];
}

// Pairs whose base advances after them, and before them.
[[noinline]] static u64 sum_pairs(in const u64 *p, in u32 count) {
    u64 sum = 0u64;
    const u64 *at = p;
    for (u32 k = 0u32; k < count; ++k) {
        sum = sum + at[0] * at[1];
        at = at + 2;
    }
    return sum;
}

[[noinline]] static u64 sum_ahead(in const u64 *p, in u32 count) {
    u64 sum = 0u64;
    const u64 *at = p;
    u32 k = 0u32;
    do {
        at = at + 2;
        sum = sum + (at[0] ^ at[1]);
        ++k;
    } while (k < count);
    return sum;
}

// A base update before the store.
[[noinline]] static u64 *advance(in u64 *p, in u64 x) {
    u64 *at = p + 2;
    *at = x;
    return at;
}

[[noinline]] static void scale_quads(in u32x4 *p, in u32 count) {
    u32x4 *at = p;
    for (u32 k = 0u32; k < count; ++k) {
        *at = *at + *at;
        at = at + 1;
    }
}

struct r3 { u8 b[3]; };
struct r12 { u32 a; u32 b; u32 c; };
struct r16 { u32 a; u32 b; u32 c; u32 d; };
struct r24 { u64 a; u64 b; u64 c; };
struct r28 { u16 h[14]; };
struct r40 { u64 v[5]; };
[[packed]] struct r13 { u8 tag; u64 value; u32 extra; };

static struct r3 g3[2];
static struct r12 g12[3];
static struct r16 g16[3];
static struct r24 g24[3];
static struct r28 g28[3];
static struct r40 g40[3];
static struct r13 g13[3];

[[noinline]] static void copy3(in struct r3 *to, in const struct r3 *from) { *to = *from; }
[[noinline]] static void copy12(in struct r12 *to, in const struct r12 *from) { *to = *from; }
[[noinline]] static void copy16(in struct r16 *to, in const struct r16 *from) { *to = *from; }
[[noinline]] static void copy24(in struct r24 *to, in const struct r24 *from) { *to = *from; }
[[noinline]] static void copy28(in struct r28 *to, in const struct r28 *from) { *to = *from; }
[[noinline]] static void copy40(in struct r40 *to, in const struct r40 *from) { *to = *from; }
[[noinline]] static void copy13(in struct r13 *to, in const struct r13 *from) { *to = *from; }

[[noinline]] static struct r40 pass40(in struct r40 r) {
    struct r40 s = r;
    s.v[0] = s.v[0] + 1u64;
    return s;
}

// Many values live across a call, in adjacent spill homes; an indirect
// call keeps the convention's clobbers, whatever the callee changes.
[[noinline]] static u64 identity(in u64 x) { return x; }
typedef u64 (*identity_fn)(in u64 x);
volatile identity_fn identity_pointer = identity;

[[noinline]] static u64 crowded(in u64 seed) {
    u64 a = seed * 3u64;
    u64 b = seed * 5u64;
    u64 c = seed * 7u64;
    u64 d = seed * 11u64;
    u64 e = seed * 13u64;
    u64 f = seed * 17u64;
    u64 g = seed * 19u64;
    u64 h = seed * 23u64;
    u64 i = seed * 29u64;
    u64 j = seed * 31u64;
    u64 k = seed * 37u64;
    u64 l = seed * 41u64;
    const u64 m = identity_pointer(seed);
    return (a ^ b) + (c ^ d) + (e ^ f) + (g ^ h) + (i ^ j) + (k ^ l) + m;
}

static u32x4 lanes_of(in u32 a, in u32 b, in u32 c, in u32 d) {
    u32x4 v = (u32x4)0u32;
    v[0] = a;
    v[1] = b;
    v[2] = c;
    v[3] = d;
    return v;
}

static u32 bytes_sum(in const u8 *p, in uptr count) {
    u32 sum = 0u32;
    for (uptr k = 0; k < count; ++k) sum = sum * 31u32 + (u32)p[k];
    return sum;
}

static void bytes_fill(in u8 *p, in uptr count, in u32 seed) {
    for (uptr k = 0; k < count; ++k) p[k] = (u8)(seed + (u32)k * 37u32);
}

global u32 test_main() {
    const u64 z = zero;
    const u32 z32 = (u32)z;
    struct words w = {1u32 + z32, 2u32, 3u32, 4u32};
    if (load_words(&w) != 3u32 + 10u32 + 21u32 + 44u32) return 1u32;
    struct signs s = {-5i32 + (i32)z32, 7i32};
    if (load_signs(&s) != -22i64) return 2u32;
    struct wide x = {100u64 + z, 7u64, 50u64, 8u64};
    if (load_wide(&x) != (100u64 ^ 7u64) + 42u64) return 3u32;
    struct singles f = {1.5f32, 2.0f32, 3.0f32, 0.5f32};
    if (load_singles(&f) != 4.5f32) return 4u32;
    struct doubles d = {9.0, 4.0};
    if (load_doubles(&d) != 2.25) return 5u32;
    struct quads q;
    q.a = lanes_of(1u32, 2u32, 3u32, 4u32 + z32);
    q.b = lanes_of(0xf0u32, 0u32, 3u32, 1u32);
    const u32x4 v = load_quads(&q);
    if (v[0] != 0xf1u32 || v[1] != 2u32 || v[2] != 0u32 || v[3] != 5u32) return 6u32;

    store_words(&w, 10u32 + z32);
    if (w.a != 10u32 || w.b != 11u32 || w.c != 20u32 || w.d != 30u32) return 7u32;
    store_wide(&x, 9u64 + z, 4u64 + z);
    if (x.a != 9u64 || x.b != 4u64 || x.c != 13u64 || x.d != 5u64) return 8u32;
    store_doubles(&d, 1.25);
    if (d.a != 1.25 || d.b != 2.5) return 9u32;
    store_quads(&q, lanes_of(1u32, 2u32, 3u32 + z32, 4u32));
    if (q.a[2] != 3u32 || q.b[0] != 2u32 || q.b[3] != 8u32) return 10u32;
    clear_wide(&x);
    if ((x.a | x.b | x.c | x.d) != 0u64) return 11u32;
    clear_words(&w);
    if (w.a != 0u32 || w.b != 0u32 || w.c != 20u32) return 12u32;

    u64 cells[3] = {5u64 + z, 6u64, 7u64};
    if (load_store_load(&cells[0], &cells[1], 99u64) != 5099u64) return 13u32;
    if (load_store_load(&cells[1], &cells[0], 1u64) != 99007u64) return 14u32;
    struct node nodes[4];
    nodes[0].next = &nodes[2];
    nodes[0].value = 1u64 + z;
    nodes[2].next = &nodes[1];
    nodes[2].value = 3u64;
    nodes[1].next = &nodes[3];
    nodes[1].value = 5u64;
    nodes[3].next = &nodes[0];
    nodes[3].value = 7u64;
    if (chase(&nodes[0], 6u32) != ((((1u64 * 31u64 + 3u64) * 31u64 + 5u64) * 31u64 + 7u64) * 31u64 + 1u64) * 31u64 + 3u64)
        return 15u32;
    volatile u64 pair[2] = {3u64, 4u64};
    if (load_volatile(&pair[0]) != 25u64) return 16u32;

    u64 series[18];
    for (u32 k = 0u32; k < 18u32; ++k) series[k] = (u64)k * 3u64 + 1u64 + z;
    u64 expected = 0u64;
    for (u32 k = 0u32; k < 8u32; ++k) expected = expected + series[2u32 * k] * series[2u32 * k + 1u32];
    if (sum_pairs(&series[0], 8u32 + z32) != expected) return 17u32;
    if (sum_pairs(&series[0], 9u32 + z32) != expected + series[16] * series[17]) return 32u32;
    expected = 0u64;
    for (u32 k = 1u32; k <= 8u32; ++k) expected = expected + (series[2u32 * k] ^ series[2u32 * k + 1u32]);
    if (sum_ahead(&series[0], 8u32 + z32) != expected) return 18u32;
    if (advance(&series[0], 77u64 + z) != &series[2] || series[2] != 77u64 || series[1] != 4u64) return 30u32;
    u32x4 lanes[3];
    for (u32 k = 0u32; k < 3u32; ++k) lanes[k] = lanes_of(k, k + 10u32, k + 20u32, k + 30u32 + z32);
    scale_quads(&lanes[0], 3u32 + z32);
    if (lanes[0][1] != 20u32 || lanes[2][0] != 4u32 || lanes[2][3] != 64u32) return 19u32;

    // Copies of records of 3, 12, 16, 24, 28, 40, and 13 packed bytes.
    bytes_fill((u8 *)&g3[1], sizeof(struct r3), 1u32 + z32);
    copy3(&g3[0], &g3[1]);
    if (bytes_sum((const u8 *)&g3[0], sizeof(struct r3)) != bytes_sum((const u8 *)&g3[1], sizeof(struct r3)))
        return 20u32;
    bytes_fill((u8 *)&g12[1], sizeof(struct r12), 2u32 + z32);
    copy12(&g12[2], &g12[1]);
    if (bytes_sum((const u8 *)&g12[2], sizeof(struct r12)) != bytes_sum((const u8 *)&g12[1], sizeof(struct r12)))
        return 21u32;
    bytes_fill((u8 *)&g16[1], sizeof(struct r16), 3u32 + z32);
    copy16(&g16[2], &g16[1]);
    if (bytes_sum((const u8 *)&g16[2], sizeof(struct r16)) != bytes_sum((const u8 *)&g16[1], sizeof(struct r16)))
        return 22u32;
    bytes_fill((u8 *)&g24[1], sizeof(struct r24), 4u32 + z32);
    copy24(&g24[0], &g24[1]);
    if (bytes_sum((const u8 *)&g24[0], sizeof(struct r24)) != bytes_sum((const u8 *)&g24[1], sizeof(struct r24)))
        return 23u32;
    bytes_fill((u8 *)&g28[1], sizeof(struct r28), 5u32 + z32);
    copy28(&g28[2], &g28[1]);
    if (bytes_sum((const u8 *)&g28[2], sizeof(struct r28)) != bytes_sum((const u8 *)&g28[1], sizeof(struct r28)))
        return 24u32;
    bytes_fill((u8 *)&g40[1], sizeof(struct r40), 6u32 + z32);
    copy40(&g40[0], &g40[1]);
    if (bytes_sum((const u8 *)&g40[0], sizeof(struct r40)) != bytes_sum((const u8 *)&g40[1], sizeof(struct r40)))
        return 25u32;
    bytes_fill((u8 *)&g13[1], sizeof(struct r13), 7u32 + z32);
    copy13(&g13[2], &g13[1]);
    if (bytes_sum((const u8 *)&g13[2], sizeof(struct r13)) != bytes_sum((const u8 *)&g13[1], sizeof(struct r13)))
        return 26u32;
    // A copy onto itself keeps its bytes.
    copy40(&g40[1], &g40[1]);
    if (bytes_sum((const u8 *)&g40[0], sizeof(struct r40)) != bytes_sum((const u8 *)&g40[1], sizeof(struct r40)))
        return 27u32;
    const struct r40 passed = pass40(g40[1]);
    if (passed.v[0] != g40[1].v[0] + 1u64 || passed.v[4] != g40[1].v[4]) return 28u32;
    if (crowded(3u64 + z) != (9u64 ^ 15u64) + (21u64 ^ 33u64) + (39u64 ^ 51u64) + (57u64 ^ 69u64) +
                                 (87u64 ^ 93u64) + (111u64 ^ 123u64) + 3u64)
        return 29u32;
    u64 spread[3] = {0u64, 0u64, 0u64};
    scatter(&spread[0], 1u64 + z, 2u64, 3u64);
    if (spread[0] != 1u64 || spread[1] != 2u64 || spread[2] != 3u64) return 31u32;
    return 0u32;
}
