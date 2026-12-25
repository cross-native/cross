// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls with equal arguments of functions whose bodies only read memory, or
// none, and of ones that change what they read. test_main returns zero when
// every pair of calls gives what two calls give.

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

static const u32 table[8] = {3, 1, 4, 1, 5, 9, 2, 6};
static u32 changing = 7;
static u32 calls;
struct Pair { u32 count, step; };

[[noinline]] static u32 computed(u32 a) {
    u32 s = a;
    for (u32 i = 0; i < 5; ++i) s = s * 31u32 + (s >> 7);
    return s;
}
[[noinline]] static u32 looked_up(u32 a) {
    u32 s = 0;
    for (u32 i = 0; i < a; ++i) s = s * 3u32 + table[i & 7];
    return s;
}
[[noinline]] static u32 reads_global(u32 a) {
    u32 s = 0;
    for (u32 i = 0; i < a; ++i) s += changing * i;
    return s;
}
[[noinline]] static u32 reads_through(const struct Pair *p) {
    u32 s = 0;
    for (u32 i = 0; i < p->count; ++i) s = s * 2u32 + p->step;
    return s;
}
[[noinline]] static u32 counts(u32 a) { ++calls; return computed(a) + calls; }
[[noinline]] static u32 advance(u32 by) { changing += by; return changing; }

[[noinline]] global u32 twice_computed(u32 a) { return computed(a) + computed(a) * 2u32; }
[[noinline]] global u32 twice_looked_up(u32 a, u32 *result) {
    const u32 first = looked_up(a);
    *result = first;
    return first ^ looked_up(a);
}
[[noinline]] global u32 twice_in_branches(u32 a, bool more) {
    u32 s = looked_up(a);
    if (more) s += looked_up(a) + looked_up(a + 1u32);
    return s;
}
[[noinline]] global u32 twice_global(u32 a) { return reads_global(a) * 2u32 + reads_global(a); }
[[noinline]] global u32 changed_global(u32 a) {
    const u32 first = reads_global(a);
    advance(1);
    return reads_global(a) - first;
}
[[noinline]] global u32 stored_global(u32 a) {
    const u32 first = reads_global(a);
    changing += 2;
    return reads_global(a) - first;
}
[[noinline]] global u32 twice_through(const struct Pair *p) { return reads_through(p) * 2u32 + reads_through(p); }
[[noinline]] global u32 changed_through(struct Pair *p, u32 *q) {
    const u32 first = reads_through(p);
    *q = 9;
    return reads_through(p) - first;
}
[[noinline]] static struct Pair pair_of(u32 a) {
    struct Pair p = {a, 1};
    for (u32 i = 0; i < a; ++i) p.step = p.step * 7u32 + i;
    return p;
}
// The call between them writes only its result, which the second one reads.
[[noinline]] global u32 changed_by_result(u32 a) {
    struct Pair p = {a, 2};
    const u32 first = reads_through(&p);
    p = pair_of(a);
    return reads_through(&p) - first;
}
[[noinline]] global u32 twice_counted(u32 a) { return counts(a) ^ counts(a); }

global u32 test_main() {
    for (u32 a = 0; a < 12; ++a) {
        expect(twice_computed(a) == computed(a) * 3u32);
        u32 seen = 1;
        expect(twice_looked_up(a, &seen) == 0 && seen == looked_up(a));
        expect(twice_in_branches(a, a % 2u32 == 1) ==
               looked_up(a) * (a % 2u32 + 1u32) + (a % 2u32 == 1 ? looked_up(a + 1u32) : 0u32));
        const u32 triangle = a * (a - 1u32) / 2u32;
        expect(twice_global(a) == 3u32 * changing * triangle && changed_global(a) == triangle && stored_global(a) == 2u32 * triangle);
        struct Pair pair = {a, 3};
        // Each step counts the doublings after it.
        const u32 weights = (1u32 << a) - 1u32;
        expect(twice_through(&pair) == 9u32 * weights);
        u32 other = 0;
        expect(changed_through(&pair, &other) == 0 && changed_through(&pair, &pair.step) == 6u32 * weights);
        const struct Pair other_pair = pair_of(a);
        expect(changed_by_result(a) == (other_pair.step - 2u32) * weights);
        const u32 before = calls;
        expect(twice_counted(a) == ((computed(a) + before + 1u32) ^ (computed(a) + before + 2u32)) && calls == before + 2u32);
    }
    expect(changing == 7u32 + 12u32 * 3u32);
    return failures;
}

global u32 test_entry() { return test_main(); }
