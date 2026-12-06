// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads of a loop that only some of its paths may write keep their value
// across the loop and load again after those paths (-ftree-pre), and a
// call's writes of other types and records keep the loads they cannot
// change (-fstrict-aliasing with -fipa-modref). A call or a store that only
// some passes run may change the bound, which the loop then reads anew; a
// write on every pass, a volatile access, and a pointer that a loop that
// runs zero times never dereferences (`broken` holds an address that no
// access may use) keep their loads. test_entry returns zero when every
// result matches, and AArch64 calls it through test_main. It runs with
// -fno-eval-calls, so that the calls run.

#include "span_limit.x"
#include "load_pre_edges.x"
#include "guarded_read.x"

struct shape { i32 count; u32 *flags; };
struct entry { i32 index; u32 flags; };
struct gauge { i32 count; f32 scale; };
struct span2 { u32 n; u32 m; };

global struct entry entries[64];
global i32 entry_count;
global f32 last_scale;
global u32 marks[16];
global i32 limit;
global i32 noted_total;
global i32 *noted;
global volatile i32 ticks;
global i32 *broken;
global struct shape *growing;
global i32 grow_budget;
global struct span2 left_span;
global struct span2 right_span;
global u32 halving;
global u32 writer_values[8] = {72u32, 18u32, 5u32, 70u32, 15u32, 1u32, 9u32, 30u32};

// Records a match; while `grow_budget` lasts, a match also extends the
// shape that `growing` names by one element.
[[noinline]] static void record(i32 index, u32 flags) {
    if (entry_count < 64) {
        entries[entry_count].index = index;
        entries[entry_count].flags = flags;
        entry_count++;
    }
    if (grow_budget > 0) {
        growing->count = growing->count + 1;
        grow_budget--;
    }
}

// The bound is read in the loop's test; only matches call.
[[noinline]] global i32 scan_shape(in const struct shape *s, in u32 mask) {
    i32 hits = 0;
    for (i32 i = 0; i < s->count; i++) {
        const u32 f = s->flags[i];
        if ((f & mask) == 0) continue;
        record(i, f);
        hits++;
    }
    return hits;
}

// A store that only some passes run may write the bound through `target`.
[[noinline]] global i32 rare_store(in const struct shape *s, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        const u32 f = s->flags[i];
        total += (i32)f;
        if (f == 7u32) *target = *target - 1;
    }
    return total;
}

// Every pass stores through `target`, which may hold the bound.
[[noinline]] global i32 every_store(in const struct shape *s, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += (i32)s->flags[i];
        *target = *target - 1;
    }
    return total;
}

// A call on every pass, which writes the bound's type through a pointer,
// keeps its read.
[[noinline]] static void note(i32 value) { *noted = *noted + value; }
[[noinline]] global i32 every_call(in const struct shape *s) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += (i32)s->flags[i];
        note(i);
    }
    return total;
}

// Writes only an f32 object: it changes no i32 or pointer.
[[noinline]] static void set_scale(f32 value) { last_scale = value; }

[[noinline]] global i32 scale_calls(in const struct gauge *g, in const u32 *values) {
    i32 total = 0;
    for (i32 i = 0; i < g->count; i++) {
        total += (i32)values[i];
        if (values[i] > 8u32) set_scale(g->scale * (f32)values[i]);
    }
    return total;
}

// A global bound, which a rare call that writes i32 objects may change.
[[noinline]] static void grow_limit() { limit = limit + 2; }
[[noinline]] global i32 global_bound(in const u32 *values) {
    i32 total = 0;
    for (i32 i = 0; i < limit; i++) {
        total += (i32)values[i];
        if (values[i] == 3u32) grow_limit();
    }
    return total;
}

// The write is in an inner loop; the outer bound is read again after it.
[[noinline]] global i32 inner_writes(in const struct shape *s, in i32 *target, in i32 rounds) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += (i32)s->flags[i];
        if (s->flags[i] == 5u32) {
            for (i32 r = 0; r < rounds; r++) *target = *target + 1;
        }
    }
    return total;
}

// A call that may write the bound, and then the loop may end.
[[noinline]] global i32 call_then_leave(in const struct shape *s, in u32 stop) {
    i32 hits = 0;
    for (i32 i = 0; i < s->count; i++) {
        const u32 f = s->flags[i];
        if ((f & 1u32) != 0) {
            record(i, f);
            if (f == stop) break;
        }
        hits++;
    }
    return hits;
}

// The bound is read twice in each pass.
[[noinline]] global i32 read_twice(in const struct shape *s, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += s->count - i;
        if (s->flags[i] == 9u32) *target = 3;
    }
    return total;
}

// Only the body reads `*p`; a loop that runs zero times must not.
[[noinline]] global i32 body_read(in const i32 *p, in i32 n, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += *p;
        if (total > 100) *target = 0;
    }
    return total;
}

// A volatile access in the loop keeps the bound's read.
[[noinline]] global i32 with_volatile(in const struct shape *s, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        ticks = ticks + 1;
        total += (i32)s->flags[i];
        if (s->flags[i] == 7u32) *target = *target - 1;
    }
    return total;
}

// Two paths of a pass may write the bound, each of them rarely: the bound's
// values meet in a cycle of phis.
[[noinline]] static void halve_shared(in u32 x) { halving = (halving + (x & 1u32)) & 15u32; }
[[noinline]] global u32 two_writers(in u32 c, in const u32 *values) {
    const struct span2 *t = (c & 2u32) != 0u32 ? &left_span : &right_span;
    u32 *p = &halving;
    u32 acc = 0u32;
    for (u32 i = 0u32; i < t->n; i = i + 1u32) {
        const u32 x = values[i & 7u32] + i;
        if (((x >> 3u32) & 15u32) == 9u32) *p = *p >> 1u32;
        acc = acc * 31u32 + x + t->m;
        if ((x & 31u32) == 19u32) halve_shared(x);
    }
    return acc;
}

global i32 *coupon_limit;
global i32 coupon_count;
global u32 coupon_sum;
global u32 seasoning[7] = {3, 5, 7, 11, 13, 17, 19};

[[noinline]] global void emit_coupon(struct Sheet *s, i32 k, u32 h) {
    *coupon_limit = *coupon_limit - 1;
    coupon_count++;
    coupon_sum += h + (u32)k;
}

// A rare call shortens the sheet once. Calling every pass consumes the
// sheet from both ends when the store aliases the bound.
static i32 coupon_cases() {
    struct Sheet s;
    s.marks = marks;
    for (i32 i = 0; i < 12; i++) marks[i] = (u32)i;
    marks[3] = 131;
    s.count = 12;
    coupon_limit = &s.count;
    coupon_count = 0;
    coupon_sum = 0;
    if ($::runtime(decode_sheet(&s, seasoning)) != 183 || s.count != 11 ||
        coupon_count != 1 || coupon_sum != 148) return 0;

    for (i32 i = 0; i < 12; i++) marks[i] = 128;
    s.count = 12;
    coupon_count = 0;
    coupon_sum = 0;
    if ($::runtime(decode_sheet(&s, seasoning)) != 768 || s.count != 6 ||
        coupon_count != 6 || coupon_sum != 903) return 0;

    i32 other = 20;
    coupon_limit = &other;
    s.count = 12;
    coupon_count = 0;
    if ($::runtime(decode_sheet(&s, seasoning)) != 1536 || other != 8 ||
        s.count != 12 || coupon_count != 12) return 0;

    s.count = 0;
    s.marks = (u32 *)1uptr;
    return $::runtime(decode_sheet(&s, seasoning)) == 0 && other == 8;
}

namespace guarded_read {
global i32 [[atomic]] signal;
[[noinline]] static i32 ordered(in const u8 *tags, in i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) {
        if (tags[i] == 1) {
            observed = i;
#if $::has_feature($::feature::atomics)
            $::atomic_store(&signal, i, $::memory::relaxed);
#endif
        } else if (tags[i] == 0) {
            sum += observed;
#if $::has_feature($::feature::atomics)
            sum += $::atomic_load(&signal, $::memory::relaxed);
#endif
        }
    }
    return sum;
}

static i32 ordered_cases() {
    i32 result = $::runtime(ordered(sample, 8));
#if $::has_feature($::feature::atomics)
    return result == 20;
#else
    return result == 10;
#endif
}
}

global u32 test_entry() {
    broken = (i32 *)1uptr;
    for (i32 i = 0; i < 16; i++) marks[i] = (u32)(i * 5 % 11);
    // 0 5 10 4 9 3 8 2 7 1 6 0 5 10 4 9
    struct shape s;
    s.flags = marks;
    s.count = 12;
    entry_count = 0;
    growing = &s;
    grow_budget = 0;
    if ($::runtime(scan_shape(&s, 1u32)) != 5 || entry_count != 5 || entries[2].index != 5)
        return 1u32;
    // The first match grows the shape by one: element 12 (5) also matches.
    entry_count = 0;
    grow_budget = 1;
    if ($::runtime(scan_shape(&s, 1u32)) != 6 || s.count != 13 || entries[5].index != 12)
        return 2u32;
    s.count = 0;
    s.flags = (u32 *)broken;
    if ($::runtime(scan_shape(&s, 1u32)) != 0) return 3u32;
    s.flags = marks;
    s.count = 12;
    i32 other = 40;
    if ($::runtime(rare_store(&s, &other)) != 55 || other != 39) return 4u32;
    // Element 8 (7) shortens the scan to 11 elements.
    if ($::runtime(rare_store(&s, &s.count)) != 55 || s.count != 11) return 5u32;
    s.count = 6;
    other = 0;
    if ($::runtime(every_store(&s, &other)) != 31 || other != -6) return 6u32;
    // Each pass shortens the scan by one.
    s.count = 12;
    if ($::runtime(every_store(&s, &s.count)) != 31 || s.count != 6) return 7u32;
    s.count = 5;
    noted_total = 0;
    noted = &noted_total;
    if ($::runtime(every_call(&s)) != 28 || noted_total != 10) return 8u32;
    struct gauge g;
    g.count = 6;
    g.scale = 0.5f32;
    last_scale = 0.0f32;
    if ($::runtime(scale_calls(&g, marks)) != 31 || last_scale != 4.5f32) return 9u32;
    limit = 6;
    if ($::runtime(global_bound(marks)) != 41 || limit != 8) return 10u32;
    limit = 0;
    if ($::runtime(global_bound((u32 *)broken)) != 0) return 11u32;
    s.count = 12;
    other = 0;
    if ($::runtime(inner_writes(&s, &other, 3)) != 55 || other != 3) return 12u32;
    // Element 1 (5) runs the inner loop twice: the scan ends after element 9.
    s.count = 8;
    if ($::runtime(inner_writes(&s, &s.count, 2)) != 49 || s.count != 10) return 13u32;
    s.count = 12;
    entry_count = 0;
    grow_budget = 1;
    if ($::runtime(call_then_leave(&s, 3u32)) != 5 || s.count != 13) return 14u32;
    entry_count = 0;
    grow_budget = 1;
    if ($::runtime(call_then_leave(&s, 2u32)) != 14 || s.count != 14) return 15u32;
    s.count = 12;
    other = 0;
    if ($::runtime(read_twice(&s, &other)) != 78 || other != 3) return 16u32;
    s.count = 12;
    if ($::runtime(read_twice(&s, &s.count)) != 50 || s.count != 3) return 17u32;
    other = 9;
    if ($::runtime(body_read(broken, 0, &other)) != 0 || other != 9) return 18u32;
    i32 eight = 8;
    if ($::runtime(body_read(&eight, 14, &other)) != 112 || other != 0) return 19u32;
    s.count = 12;
    ticks = 0;
    if ($::runtime(with_volatile(&s, &s.count)) != 55 || s.count != 11 || ticks != 11)
        return 20u32;
    left_span.n = 12u32;
    left_span.m = 3u32;
    right_span.n = 5u32;
    right_span.m = 7u32;
    halving = 9u32;
    if ($::runtime(two_writers(2u32, writer_values)) != 2254779555u32 || halving != 3u32)
        return 21u32;
    if ($::runtime(two_writers(0u32, writer_values)) != 73748685u32 || halving != 2u32)
        return 22u32;
    if (!coupon_cases()) return 23u32;
    if (!edge_scan::cases()) return 24u32;
    if (!guarded_read::cases() || !guarded_read::ordered_cases()) return 25u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
