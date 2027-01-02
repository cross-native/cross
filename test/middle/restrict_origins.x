// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Ways in which a second pointer comes from a restrict parameter: through
// bytes, records, atomic and volatile objects, integers, loops and calls.
// Each `*_meet` function stores through it between two reads of the
// parameter's object, and the second read has to see the store.

struct Link { i32 *ptr; uptr tag; };

[[noinline]] global i32 copy_meet(i32 *restrict p, u8 *bytes) {
    struct Link src = {p, 7}, dst;
    $::memcpy(bytes, &src, sizeof(src));
    $::memcpy(&dst, bytes, sizeof(dst));
    const i32 first = *p;
    *dst.ptr = (i32)dst.tag;
    return first + *p;
}

[[noinline]] static struct Link advance(struct Link x, uptr n) {
    return (struct Link){x.ptr + n, x.tag + 1};
}

[[noinline]] global i32 value_meet(i32 *restrict p, uptr n) {
    const struct Link x = advance((struct Link){p, 8}, n);
    const i32 first = *p;
    *x.ptr = (i32)x.tag;
    return first + *p;
}

[[noinline]] global i32 array_meet(i32 *restrict p, struct Link *a, u32 n) {
    a[0] = (struct Link){p, 0};
    for (u32 i = 1; i < n; ++i)
        a[i] = (struct Link){a[i - 1].ptr, i};
    const i32 first = *p;
    *a[n - 1].ptr = 11;
    return first + *p;
}

static i32 test_records() {
    i32 v = 1;
    u8 bytes[sizeof(struct Link)];
    struct Link a[5];
    if (copy_meet(&v, bytes) != 8 || v != 7) return 1;
    if (value_meet(&v, 0) != 16 || v != 9) return 2;
    if (array_meet(&v, a, 5) != 20 || v != 11 || a[4].tag != 4) return 3;
    return 0;
}

typedef i32 *Ptr;

#if $::has_feature($::feature::atomics)
[[noinline]] global i32 atomic_meet(i32 *restrict p, Ptr [[atomic]] *slot) {
    $::atomic_store(slot, p, $::memory::relaxed);
    i32 *q = $::atomic_exchange(slot, (i32 *)0, $::memory::relaxed);
    const i32 first = *p;
    *q = 7;
    return first + *p;
}
#endif

[[noinline]] global i32 volatile_meet(i32 *restrict p, i32 *volatile *slot) {
    *slot = p;
    i32 *q = *slot;
    const i32 first = *p;
    *q = 9;
    return first + *p;
}

static i32 test_qualified() {
    i32 v = 1;
    i32 *volatile saved = 0;
#if $::has_feature($::feature::atomics)
    Ptr [[atomic]] cell = 0;
    if (atomic_meet(&v, &cell) != 8 || v != 7 || cell != 0) return 1;
#endif
    v = 7;
    if (volatile_meet(&v, &saved) != 16 || v != 9 || saved != &v) return 2;
    return 0;
}

[[noinline]] global i32 halves_meet(i32 *restrict p, u32 shift) {
    const u32 lo = (u32)(uptr)p, hi = (u32)((u64)(uptr)p >> 32);
    i32 *q = (i32 *)(uptr)(((u64)hi << shift) | lo);
    const i32 first = *p;
    *q = 7;
    return first + *p;
}

[[noinline]] global i32 mask_meet(i32 *restrict p, uptr offset) {
    i32 *q = (i32 *)(((uptr)p + offset) & ~(uptr)3);
    const i32 first = *p;
    *q = 9;
    return first + *p;
}

[[noinline]] global i32 xor_meet(i32 *restrict p, uptr key, uptr undo) {
    const uptr encoded = (uptr)p ^ key;
    i32 *q = (i32 *)(encoded ^ undo);
    const i32 first = *p;
    *q = 11;
    return first + *p;
}

[[noinline]] global i32 index_meet(i32 *restrict p, uptr index, uptr at) {
    i32 *q = (i32 *)(index * sizeof(i32) + (uptr)p);
    const i32 first = p[at];
    *q = 13;
    return first + p[at];
}

static i32 test_integers() {
    const uptr key = (uptr)0xa5a55a5af00dbeefu64;
    i32 a[3] = {1, 2, 3};
    if (halves_meet(a, 32) != 8 || a[0] != 7) return 1;
    if (mask_meet(a, 3) != 16 || a[0] != 9) return 2;
    if (xor_meet(a, key, key) != 20 || a[0] != 11) return 3;
    if (index_meet(a, 2, 2) != 16 || a[2] != 13) return 4;
    return 0;
}

[[noinline]] global i32 swap_meet(i32 *restrict p, i32 *other, u32 n) {
    i32 *q = other, *r = p;
    while (n--) {
        i32 *tmp = q; q = r; r = tmp;
    }
    const i32 first = *p;
    *q = 7;
    return first + *p;
}

[[noinline]] global i32 follow_meet(i32 *restrict p, i32 **links, u32 n) {
    links[1] = p;
    i32 *q = p;
    while (n--) q = links[*q];
    const i32 first = *p;
    *q = 9;
    return first + *p;
}

[[noinline]] global i32 switch_meet(i32 *restrict p, i32 *other, const u8 *path, u32 n) {
    i32 *q = other;
    while (n--) switch (*path++) {
        case 0: q = p; break;
        case 1: q = other; break;
        default: q = p + 1; break;
    }
    const i32 first = *p;
    *q = 11;
    return first + *p;
}

static i32 test_loops() {
    i32 a[2] = {0, 1}, b = 1;
    i32 *links[2] = {&b, 0};
    const u8 path[3] = {2, 1, 0};
    if (follow_meet(a, links, 4) != 9 || a[0] != 9) return 1;
    if (swap_meet(a, &b, 5) != 16 || a[0] != 7 || b != 1) return 2;
    if (switch_meet(a, &b, path, 3) != 18 || a[0] != 11 || b != 1) return 3;
    return 0;
}

[[always_inline]] static inline i32 update(i32 *p, i32 *q, i32 value) {
    const i32 first = *p;
    *q = value;
    return first + *p;
}
[[noinline, variadic(void *ap "va_list")]] static i32 *pick(u32 skip, ...) {
    while (skip--) (void)$::variadic_next(ap, i32 *);
    return $::variadic_next(ap, i32 *);
}
[[noinline]] global i32 variadic_meet(i32 *restrict p, i32 *other, u32 skip) {
    return update(p, pick(skip, other, other, other, other, other, p), 7);
}

static i32 *offset(i32 *p, uptr n) { return p + n; }
static typeof(offset) *volatile callback = offset;
[[noinline]] global i32 indirect_meet(i32 *restrict p, typeof(offset) *f, uptr n) {
    return update(p, f(p, n), 9);
}

[[always_inline]] static inline i32 *choose(i32 *a, i32 *b, bool use_a) { return use_a ? a : b; }
[[noinline]] global i32 inline_meet(i32 *restrict p, i32 *other, bool use_p) {
    return update(p, choose(p, other, use_p), 11);
}

[[noinline]] static i32 *rotate(i32 *a, i32 *b, u32 n) {
    if (n == 0) return a;
    [[musttail]] return rotate(b, a, n - 1);
}
[[noinline]] global i32 tail_meet(i32 *restrict p, i32 *other, u32 n) {
    return update(p, rotate(other, p, n), 13);
}

static i32 test_calls() {
    i32 v = 1, other = 2;
    if (variadic_meet(&v, &other, 5) != 8 || v != 7 || other != 2) return 1;
    if (indirect_meet(&v, callback, 0) != 16 || v != 9) return 2;
    if (inline_meet(&v, &other, true) != 20 || v != 11 || other != 2) return 3;
    if (tail_meet(&v, &other, 5) != 24 || v != 13 || other != 2) return 4;
    return 0;
}

[[noinline]] global i32 modes_meet(inout i32 *cursor, i32 *restrict p, out i32 *dest, bool use_p) {
    dest = cursor = use_p ? p : cursor;
    const i32 first = *p;
    *dest = 7;
    return first + *p;
}
// Keep 65 distinct restricted pointers live to cross the 64-bit tracking limit.
typedef i32 *restrict R;
[[noinline]] global i32 wide_meet(
    R p1, R p2, R p3, R p4, R p5, R p6, R p7, R p8, R p9, R p10, R p11, R p12, R p13,
    R p14, R p15, R p16, R p17, R p18, R p19, R p20, R p21, R p22, R p23, R p24, R p25, R p26,
    R p27, R p28, R p29, R p30, R p31, R p32, R p33, R p34, R p35, R p36, R p37, R p38, R p39,
    R p40, R p41, R p42, R p43, R p44, R p45, R p46, R p47, R p48, R p49, R p50, R p51, R p52,
    R p53, R p54, R p55, R p56, R p57, R p58, R p59, R p60, R p61, R p62, R p63,
    i32 *restrict p64, i32 *restrict p65, bool last) {
    const i32 sum = *p1 + *p2 + *p3 + *p4 + *p5 + *p6 + *p7 + *p8 + *p9 + *p10 + *p11 + *p12 + *p13 +
        *p14 + *p15 + *p16 + *p17 + *p18 + *p19 + *p20 + *p21 + *p22 + *p23 + *p24 + *p25 + *p26 +
        *p27 + *p28 + *p29 + *p30 + *p31 + *p32 + *p33 + *p34 + *p35 + *p36 + *p37 + *p38 + *p39 +
        *p40 + *p41 + *p42 + *p43 + *p44 + *p45 + *p46 + *p47 + *p48 + *p49 + *p50 + *p51 + *p52 +
        *p53 + *p54 + *p55 + *p56 + *p57 + *p58 + *p59 + *p60 + *p61 + *p62 + *p63;
    const i32 first = *p64 + *p65;
    *(last ? p65 : p64) = sum;
    return first + *p64 + *p65;
}

static i32 test_parameters() {
    i32 v = 1, other = 2, *cursor = &other, *dest;
    if (modes_meet(cursor, &v, dest, true) != 8 || v != 7) return 1;
    if (cursor != &v || dest != &v || other != 2) return 2;
    i32 a[65] = {7};
    for (u32 n = 0; n < 2; ++n) {
        i32 result = wide_meet(a, a+1, a+2, a+3, a+4, a+5, a+6, a+7, a+8, a+9, a+10, a+11, a+12,
            a+13, a+14, a+15, a+16, a+17, a+18, a+19, a+20, a+21, a+22, a+23, a+24, a+25,
            a+26, a+27, a+28, a+29, a+30, a+31, a+32, a+33, a+34, a+35, a+36, a+37, a+38,
            a+39, a+40, a+41, a+42, a+43, a+44, a+45, a+46, a+47, a+48, a+49, a+50, a+51,
            a+52, a+53, a+54, a+55, a+56, a+57, a+58, a+59, a+60, a+61, a+62, a+63, a+64, n != 0);
        if (result != (n == 0 ? 7 : 21) || a[63 + n] != 7) return (i32)n + 3;
    }
    return 0;
}

global i32 test_main() {
    i32 failed = 0;
    if ((failed = test_records()) != 0) return 10 + failed;
    if ((failed = test_qualified()) != 0) return 20 + failed;
    if ((failed = test_integers()) != 0) return 30 + failed;
    if ((failed = test_loops()) != 0) return 40 + failed;
    if ((failed = test_calls()) != 0) return 50 + failed;
    if ((failed = test_parameters()) != 0) return 60 + failed;
    return 0;
}

global i32 test_entry() { return test_main(); }
