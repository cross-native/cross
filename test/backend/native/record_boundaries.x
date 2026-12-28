// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records at call and return boundaries: arguments that the ABI passes in
// registers, on the stack, or both, read from pointers, objects, locals,
// elements, members, and literals; callees that modify their parameters;
// arguments whose source a later argument changes; results built in
// locals, literals, and other calls, delivered into locals, globals,
// objects the callee can reach, and through pointers; returned records
// copied over storage they overlap; literals whose entries read their
// destination; and records that one call returns and another takes.
// record_boundaries_entry returns 1 when every check holds, and otherwise
// the number of the first that fails.

struct w3 { u8 a; u8 b; u8 c; };
struct w8 { u32 a; u32 b; };
struct w16 { u64 first; u64 second; };
struct w13 { u8 v[13]; };
struct mixed { f64 x; u32 n; f32 y; };
struct w24 { u32 v[6]; };
struct wide { u64 a; u64 b; u32 c; };
struct w64 { u32 v[16]; };
struct big { u32 v[64]; };
struct outer { u32 head; struct w64 inner; u32 tail; };

// Order-sensitive digests, so that a moved or lost word shows.
[[noinline]] static u32 digest(in const u32 *v, in u32 count) {
    u32 h = 7u32;
    for (u32 i = 0u32; i < count; ++i) h = h * 31u32 + v[i] + i;
    return h;
}

[[noinline]] static u32 bytes_digest(in const u8 *v, in u32 count) {
    u32 h = 5u32;
    for (u32 i = 0u32; i < count; ++i) h = h * 33u32 + v[i];
    return h;
}

[[noinline]] static void fill64(in struct w64 *r, in u32 seed) {
    for (u32 i = 0u32; i < 16u32; ++i) r->v[i] = seed * 100u32 + i;
}

[[noinline]] static void fill_big(in struct big *r, in u32 seed) {
    for (u32 i = 0u32; i < 64u32; ++i) r->v[i] = seed * 1000u32 + i * 3u32;
}

// ---- Arguments ----

[[noinline]] static u32 take3(in struct w3 r) { return (u32)r.a * 65536u32 + (u32)r.b * 256u32 + (u32)r.c; }
[[noinline]] static u32 change3(in struct w3 *r) { r->a = 99u8; return 7u32; }
[[noinline]] static u32 add3(in struct w3 r, in u32 k) {
    return (u32)r.a * 65536u32 + (u32)r.b * 256u32 + r.c + k;
}
[[noinline]] static u32 snapshot3(in struct w3 *r) { return add3(*r, change3(r)); }
[[noinline]] static u32 take8(in struct w8 r) { return r.a * 3u32 + r.b; }
[[noinline]] static u32 change8(in struct w8 *r) { r->a = 999u32; return 7u32; }
[[noinline]] static u32 add8(in struct w8 r, in u32 k) { return r.a * 3u32 + r.b + k; }
[[noinline]] static u32 snapshot8(in struct w8 *r) { return add8(*r, change8(r)); }
[[noinline]] static u64 take16(in struct w16 r) { return r.first * 3u64 + r.second; }
[[noinline]] static u64 from_pointer16(in const struct w16 *r) { return take16(*r); }

// Only the first argument strips the qualifier on the shared load.
[[noinline]] static u64 combine16(struct w16 a, const struct w16 b) {
    return a.first * 3u64 + b.second;
}
[[noinline]] static u64 twice16(const struct w16 *r) { return combine16(*r, *r); }
[[noinline]] static u32 take13(in struct w13 r) { return bytes_digest(r.v, 13u32); }
[[noinline]] static f64 take_mixed(in struct mixed r) { return r.x + (f64)r.n + (f64)r.y; }
[[noinline]] static u32 take24(in struct w24 r) { return digest(r.v, 6u32); }
[[noinline]] static u64 take_wide(in struct wide r) { return r.a * 3u64 + r.b + (u64)r.c; }
[[noinline]] static u32 take64(in struct w64 r) { return digest(r.v, 16u32); }
[[noinline]] static u32 take_big(in struct big r) { return digest(r.v, 64u32); }

// The callee's parameter is its own: changing it leaves the argument.
[[noinline]] static u32 bump64(in struct w64 r) {
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] += 1000u32;
    return digest(r.v, 16u32);
}

[[noinline]] static u32 bump_big(in struct big r) {
    r.v[0] = 77u32;
    r.v[63] = 99u32;
    return digest(r.v, 64u32);
}

// Scalars around records, so that records start in registers and continue
// on the stack.
[[noinline]] static u32 around(in u32 a, in struct w24 r, in u32 b, in struct w64 s, in u32 c) {
    return a * 7u32 + digest(r.v, 6u32) * 3u32 + b + digest(s.v, 16u32) + c * 11u32;
}

[[noinline]] static u32 two64(in struct w64 x, in struct w64 y) {
    return digest(x.v, 16u32) ^ (digest(y.v, 16u32) * 3u32);
}

global struct w64 global64;
global struct big global_big;
global struct w64 table64[3];

[[noinline]] static u32 overwrite(in struct w64 *p) {
    p->v[0] = 4444u32;
    p->v[15] = 5555u32;
    return 1u32;
}

// The record that an argument reads is its value before a later argument
// changes it.
[[noinline]] static u32 changed_later(in struct w64 *p) {
    return two64(*p, (struct w64){ .v = { overwrite(p) } });
}

[[noinline]] static u32 from_pointer(in const struct w64 *p) { return take64(*p); }
[[noinline]] static u32 from_global() { return take64(global64); }
[[noinline]] static u32 from_element(in u32 i) { return take64(table64[i]); }
[[noinline]] static u32 from_member(in const struct outer *o) { return take64(o->inner); }
[[noinline]] static u32 from_literal(in u32 a) { return take64((struct w64){ .v = { a, a + 1u32, [15] = a * 2u32 } }); }
[[noinline]] static u32 twice(in const struct w64 *p) { return two64(*p, *p); }

static i32 arguments() {
    struct w3 r3 = { 1u8, 2u8, 3u8 };
    if (take3(r3) != 0x010203u32 || snapshot3(&r3) != 0x01020au32 || r3.a != 99u8)
        return 10;
    struct w8 r8 = { 5u32, 6u32 };
    if (take8(r8) != 21u32 || snapshot8(&r8) != 28u32 || r8.a != 999u32) return 11;
    struct w16 r16 = { 0x100000003u64, 0x100000005u64 };
    if (from_pointer16(&r16) != 0x40000000eu64) return 29;
    if (twice16(&r16) != 0x40000000eu64) return 82;
    struct w13 r13;
    for (u32 i = 0u32; i < 13u32; ++i) r13.v[i] = (u8)(i * 9u32 + 1u32);
    if (take13(r13) != bytes_digest(r13.v, 13u32)) return 12;
    struct mixed rm = { 1.5, 7u32, 2.25f32 };
    if (take_mixed(rm) != 10.75) return 13;
    struct w24 r24 = { { 1u32, 2u32, 3u32, 4u32, 5u32, 6u32 } };
    if (take24(r24) != digest(r24.v, 6u32)) return 14;
    struct wide rw = { 0x100000000u64, 7u64, 9u32 };
    if (take_wide(rw) != 0x300000010u64) return 15;
    struct w64 r64;
    fill64(&r64, 3u32);
    const u32 expect64 = digest(r64.v, 16u32);
    if (take64(r64) != expect64) return 16;
    if (bump64(r64) == expect64 || take64(r64) != expect64 || r64.v[0] != 300u32) return 17;
    if (from_pointer(&r64) != expect64) return 18;
    fill64(&global64, 4u32);
    if (from_global() != digest(global64.v, 16u32)) return 19;
    fill64(&table64[2], 5u32);
    if (from_element(2u32) != digest(table64[2].v, 16u32)) return 20;
    struct outer o;
    o.head = 1u32;
    fill64(&o.inner, 6u32);
    o.tail = 2u32;
    if (from_member(&o) != digest(o.inner.v, 16u32)) return 21;
    struct w64 lit = { { 8u32, 9u32, [15] = 16u32 } };
    if (from_literal(8u32) != digest(lit.v, 16u32)) return 22;
    if (twice(&r64) != (expect64 ^ (expect64 * 3u32))) return 23;
    struct big rb;
    fill_big(&rb, 2u32);
    const u32 expect_big = digest(rb.v, 64u32);
    if (take_big(rb) != expect_big) return 24;
    if (bump_big(rb) == expect_big || rb.v[0] != 2000u32 || rb.v[63] != 2189u32) return 25;
    if (around(1u32, r24, 2u32, r64, 3u32) !=
        7u32 + digest(r24.v, 6u32) * 3u32 + 2u32 + expect64 + 33u32) return 26;
    struct w64 before = r64;
    struct w64 after = r64;
    after.v[0] = 4444u32;
    after.v[15] = 5555u32;
    struct w64 marker = { { 1u32 } };
    if (changed_later(&r64) != (digest(before.v, 16u32) ^ (digest(marker.v, 16u32) * 3u32)))
        return 27;
    if (r64.v[0] != 4444u32 || r64.v[15] != 5555u32 || digest(r64.v, 16u32) != digest(after.v, 16u32))
        return 28;
    return 0;
}

// ---- Results ----

[[noinline]] static struct w64 make64(in u32 seed) {
    struct w64 r;
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] = seed * 100u32 + i;
    return r;
}

[[noinline]] static struct w64 copy64(in const struct w64 *p) { return *p; }

[[noinline]] static struct w64 literal64(in u32 a, in u32 b) {
    return (struct w64){ .v = { a, b, [15] = a ^ b } };
}

[[noinline]] static struct w64 relay64(in u32 seed) { return make64(seed + 1u32); }

[[noinline]] static struct w64 pick64(in bool first, in const struct w64 *p, in const struct w64 *q) {
    if (first) return *p;
    return *q;
}

[[noinline]] static struct w64 either64(in bool made, in u32 seed) {
    if (made) return make64(seed);
    struct w64 r = { { seed } };
    return r;
}

[[noinline]] static struct big make_big(in u32 seed) {
    struct big r;
    for (u32 i = 0u32; i < 64u32; ++i) r.v[i] = seed + i * 7u32;
    return r;
}

[[noinline]] static struct w3 make3(in u8 a) { return (struct w3){ a, (u8)(a + 1u8), (u8)(a + 2u8) }; }
[[noinline]] static struct w13 make13(in u8 a) {
    struct w13 r;
    for (u32 i = 0u32; i < 13u32; ++i) r.v[i] = (u8)(a + (u8)i);
    return r;
}
[[noinline]] static struct mixed make_mixed(in u32 n) { return (struct mixed){ (f64)n * 0.5, n, 1.0f32 }; }
[[noinline]] static struct wide make_wide(in u64 a) { return (struct wide){ a, a + 1u64, 3u32 }; }

// Small records that registers return, read from memory.
[[noinline]] static struct w3 copy3(in const struct w3 *p) { return *p; }
[[noinline]] static struct w13 copy13(in const struct w13 *p) { return *p; }
[[noinline]] static struct mixed copy_mixed(in const struct mixed *p) { return *p; }
[[noinline]] static struct wide copy_wide(in const struct wide *p) { return *p; }
[[noinline]] static struct w24 pick24(in bool first, in const struct w24 *p, in const struct w24 *q) {
    if (first) return *p;
    return *q;
}

// A callee that reads the object its result replaces sees it whole.
global struct w64 *published;

[[noinline]] static struct w64 mirror_published() {
    struct w64 r;
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] = published->v[15u32 - i] + 1u32;
    return r;
}

[[noinline]] static struct w64 mirror_global() {
    struct w64 r;
    for (u32 i = 0u32; i < 16u32; ++i) r.v[i] = global64.v[15u32 - i] + 2u32;
    return r;
}

[[noinline]] static void into_pointer(in struct w64 *to, in u32 seed) { *to = make64(seed); }

[[noinline]] static u32 into_local(in u32 seed) {
    struct w64 x = make64(seed);
    return x.v[0] + x.v[15];
}

[[noinline]] static u32 reassigned(in u32 seed) {
    struct w64 x = make64(seed);
    x = make64(x.v[2]);
    return x.v[1];
}

[[noinline]] static u32 escaped_local() {
    struct w64 x;
    fill64(&x, 9u32);
    published = &x;
    x = mirror_published();
    published = (struct w64 *)0;
    for (u32 i = 0u32; i < 16u32; ++i)
        if (x.v[i] != 900u32 + (15u32 - i) + 1u32) return 0u32;
    return 1u32;
}

// The argument is read before the result replaces it.
[[noinline]] static struct w64 shift64(in struct w64 r) {
    for (u32 i = 0u32; i < 15u32; ++i) r.v[i] = r.v[i + 1u32];
    r.v[15] = 0u32;
    return r;
}

[[noinline]] static u32 self_update(in u32 seed) {
    struct w64 x = make64(seed);
    x = shift64(x);
    return x.v[0] + x.v[14] + x.v[15];
}

static i32 results() {
    struct w64 expect;
    fill64(&expect, 2u32);
    struct w64 r = make64(2u32);
    if (digest(r.v, 16u32) != digest(expect.v, 16u32)) return 30;
    struct w64 c = copy64(&expect);
    if (digest(c.v, 16u32) != digest(expect.v, 16u32)) return 31;
    struct w64 l = literal64(3u32, 5u32);
    if (l.v[0] != 3u32 || l.v[1] != 5u32 || l.v[2] != 0u32 || l.v[15] != 6u32) return 32;
    struct w64 rel = relay64(4u32);
    if (rel.v[0] != 500u32 || rel.v[15] != 515u32) return 33;
    struct w64 other;
    fill64(&other, 8u32);
    if (pick64((bool)1, &expect, &other).v[3] != 203u32) return 34;
    if (pick64((bool)0, &expect, &other).v[3] != 803u32) return 35;
    if (either64((bool)1, 6u32).v[7] != 607u32) return 36;
    struct w64 e = either64((bool)0, 6u32);
    if (e.v[0] != 6u32 || e.v[7] != 0u32) return 37;
    struct big b = make_big(10u32);
    if (b.v[0] != 10u32 || b.v[63] != 451u32) return 38;
    struct w3 r3 = make3(4u8);
    if (r3.a != 4u8 || r3.c != 6u8) return 39;
    struct w13 r13 = make13(20u8);
    if (r13.v[0] != 20u8 || r13.v[12] != 32u8) return 40;
    struct mixed rm = make_mixed(6u32);
    if (rm.x != 3.0 || rm.n != 6u32 || rm.y != 1.0f32) return 41;
    struct wide rw = make_wide(0x123456789u64);
    if (rw.a != 0x123456789u64 || rw.b != 0x12345678au64 || rw.c != 3u32) return 42;
    struct w3 c3 = copy3(&r3);
    if (c3.a != 4u8 || c3.b != 5u8 || c3.c != 6u8) return 90;
    struct w13 c13 = copy13(&r13);
    if (bytes_digest(c13.v, 13u32) != bytes_digest(r13.v, 13u32)) return 91;
    struct mixed cm = copy_mixed(&rm);
    if (cm.x != 3.0 || cm.n != 6u32 || cm.y != 1.0f32) return 92;
    struct wide cw = copy_wide(&rw);
    if (cw.a != rw.a || cw.b != rw.b || cw.c != 3u32) return 93;
    struct w24 p24 = { { 1u32, 2u32, 3u32, 4u32, 5u32, 6u32 } };
    struct w24 q24 = { { 7u32, 8u32, 9u32, 10u32, 11u32, 12u32 } };
    if (pick24((bool)1, &p24, &q24).v[5] != 6u32 || pick24((bool)0, &p24, &q24).v[0] != 7u32)
        return 94;
    fill64(&global64, 1u32);
    global64 = mirror_global();
    for (u32 i = 0u32; i < 16u32; ++i)
        if (global64.v[i] != 100u32 + (15u32 - i) + 2u32) return 43;
    global64 = make64(7u32);
    if (global64.v[9] != 709u32) return 44;
    struct w64 target;
    into_pointer(&target, 3u32);
    if (target.v[0] != 300u32 || target.v[15] != 315u32) return 45;
    if (into_local(5u32) != 1015u32) return 46;
    if (reassigned(1u32) != 10201u32) return 47;
    if (escaped_local() != 1u32) return 48;
    if (self_update(2u32) != 201u32 + 215u32) return 49;
    return 0;
}

// ---- Overlap ----

global u32 words[96];

static struct big get_big(in const struct big *from) { return *from; }
static struct w64 get64(in const struct w64 *from) { return *from; }

[[noinline]] static void returned_big(in struct big *to, in const struct big *from) { *to = get_big(from); }
[[noinline]] static void returned64(in struct w64 *to, in const struct w64 *from) { *to = get64(from); }

static void number_words() {
    for (u32 i = 0u32; i < 96u32; ++i) words[i] = i * 5u32 + 1u32;
}

// A returned record is a value: copying it over its own source keeps every
// word, whichever way the two overlap.
static i32 overlap() {
    const u32 offsets[5] = { 0u32, 1u32, 7u32, 16u32, 31u32 };
    for (u32 k = 0u32; k < 5u32; ++k) {
        const u32 d = offsets[k];
        number_words();
        returned_big((struct big *)&words[d], (const struct big *)&words[0]);
        for (u32 i = 0u32; i < 64u32; ++i)
            if (words[d + i] != i * 5u32 + 1u32) return 50;
        number_words();
        returned_big((struct big *)&words[0], (const struct big *)&words[d]);
        for (u32 i = 0u32; i < 64u32; ++i)
            if (words[i] != (d + i) * 5u32 + 1u32) return 51;
        number_words();
        returned64((struct w64 *)&words[d], (const struct w64 *)&words[0]);
        for (u32 i = 0u32; i < 16u32; ++i)
            if (words[d + i] != i * 5u32 + 1u32) return 52;
        number_words();
        returned64((struct w64 *)&words[0], (const struct w64 *)&words[d]);
        for (u32 i = 0u32; i < 16u32; ++i)
            if (words[i] != (d + i) * 5u32 + 1u32) return 53;
    }
    return 0;
}

// ---- Literals ----

[[noinline]] static void swap_ends(in struct big *p) {
    *p = (struct big){ .v = { p->v[63], p->v[0], [62] = p->v[1], p->v[62] } };
}

[[noinline]] static void choose_ends(in struct w24 *p, in bool c) {
    *p = (struct w24){ .v = { c ? p->v[5] : 7u32, p->v[0], [5] = p->v[4] } };
}

[[noinline]] static u32 effect_count(in struct big *p) {
    p->v[10] = 1234u32;
    return 9u32;
}

[[noinline]] static void entry_effect(in struct big *p) {
    *p = (struct big){ .v = { p->v[10], effect_count(p), p->v[10] } };
}

// A literal's entries read what its destination held before the literal.
static i32 literals() {
    struct big b;
    fill_big(&b, 1u32);
    swap_ends(&b);
    if (b.v[0] != 1189u32 || b.v[1] != 1000u32 || b.v[2] != 0u32 || b.v[61] != 0u32 ||
        b.v[62] != 1003u32 || b.v[63] != 1186u32) return 60;
    struct w24 w = { { 1u32, 2u32, 3u32, 4u32, 5u32, 6u32 } };
    choose_ends(&w, (bool)1);
    if (w.v[0] != 6u32 || w.v[1] != 1u32 || w.v[2] != 0u32 || w.v[5] != 5u32) return 61;
    choose_ends(&w, (bool)0);
    if (w.v[0] != 7u32 || w.v[1] != 6u32 || w.v[5] != 0u32) return 62;
    fill_big(&b, 2u32);
    entry_effect(&b);
    if (b.v[0] != 2030u32 || b.v[1] != 9u32 || b.v[2] != 1234u32 || b.v[10] != 0u32) return 63;
    return 0;
}

// ---- Nested calls ----

[[noinline]] static u32 nested(in u32 seed) { return take64(make64(seed)); }
[[noinline]] static u32 nested_two(in u32 seed) { return two64(make64(seed), relay64(seed)); }
[[noinline]] static struct w64 nested_return(in u32 seed) { return shift64(make64(seed)); }
[[noinline]] static u32 nested_big(in u32 seed) { return take_big(make_big(seed)); }

static i32 nesting() {
    struct w64 m = make64(3u32);
    if (nested(3u32) != digest(m.v, 16u32)) return 70;
    struct w64 n = make64(4u32);
    if (nested_two(3u32) != (digest(m.v, 16u32) ^ (digest(n.v, 16u32) * 3u32))) return 71;
    struct w64 s = nested_return(5u32);
    if (s.v[0] != 501u32 || s.v[14] != 515u32 || s.v[15] != 0u32) return 72;
    struct big b = make_big(6u32);
    if (nested_big(6u32) != digest(b.v, 64u32)) return 73;
    return 0;
}

// ---- Volatile records ----

global volatile struct w8 device;

[[noinline]] static u32 from_device() { return take8(device); }
[[noinline]] static struct w8 make8(in u32 a) { return (struct w8){ a, a * 2u32 }; }
[[noinline]] static void to_device(in u32 a) { device = make8(a); }

static i32 volatiles() {
    to_device(21u32);
    if (device.a != 21u32 || device.b != 42u32) return 80;
    if (from_device() != 105u32) return 81;
    return 0;
}

[[link_name("record_boundaries_entry")]]
global i32 record_boundaries_entry() {
    i32 status = arguments();
    if (status == 0) status = results();
    if (status == 0) status = overlap();
    if (status == 0) status = literals();
    if (status == 0) status = nesting();
    if (status == 0) status = volatiles();
    return status == 0 ? 1 : status;
}
