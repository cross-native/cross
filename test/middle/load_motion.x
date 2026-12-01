// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads whose bytes a loop does not write may run once, before the loop;
// the others keep their place. A store to the same object, a store through
// another pointer of the same type, a call, and a volatile access keep the
// loads they may affect, a load that only some passes run stays, and a loop
// that runs zero times reads nothing through a pointer that the source
// never dereferences there (`broken` holds an address that no access may
// use), and a read that may fault stays after a call that may not return.
// Constant-bound counted loops, guarded loops, searches that return from
// the loop, floating comparisons, and nested loops are covered.
// test_entry returns zero when every result matches, and AArch64 calls it
// through test_main. It runs with -fno-eval-calls, so that the calls run.

struct item { i32 value; i32 flag; i32 pad[2]; };
struct span { i32 count; struct item *items; };
struct fspan { i32 count; f32 *values; };
struct box { i32 lo; i32 hi; };

global struct item items[8];
global struct span primary;
global struct span empty;
global i32 unrelated;
global i32 *broken;
global volatile u32 ticks;
global i32 table[12] = {3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8};
global i32 window[56];
global u8 bytes[256];
global f32 weights[6];
global struct fspan fspan_values;

[[noinline]] global i32 span_total(in const struct span *s) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) total += s->items[i].value;
    return total;
}

// Each flagged item drops the last one: the count changes in the loop.
[[noinline]] global i32 shrinking(in struct span *s) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += s->items[i].value;
        if (s->items[i].flag != 0) s->count = s->count - 1;
    }
    return total;
}

// `target` may point to s->count.
[[noinline]] global i32 other_pointer(in const struct span *s, in i32 *target) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += s->items[i].value;
        *target = *target - 1;
    }
    return total;
}

[[noinline]] global void trim(in struct span *s) { s->count = s->count - 2; }

[[noinline]] global i32 with_call(in struct span *s) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        total += s->items[i].value;
        if (total > 12) trim(s);
    }
    return total;
}

[[noinline]] global i32 with_volatile(in const struct span *s) {
    i32 total = 0;
    for (i32 i = 0; i < s->count; i++) {
        ticks = ticks + 1u32;
        total += s->items[i].value;
    }
    return total;
}

// Only pass k reads *p.
[[noinline]] global i32 some_passes(in const i32 *p, in i32 n, in i32 k) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        if (i == k) total += *p;
        total += i;
    }
    return total;
}

// Every pass reads *p, and none runs when n is not positive.
[[noinline]] global i32 every_pass(in const i32 *p, in i32 n) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) total += *p + i;
    return total;
}

[[noinline]] global i32 noted(in i32 x) { return x * 3; }

// The local record's address is never taken: the call cannot change it.
[[noinline]] global i32 local_with_call(in i32 n, in i32 seed) {
    struct box bounds;
    bounds.lo = seed;
    bounds.hi = seed * 2 + 1;
    i32 total = 0;
    for (i32 i = 0; i < n; i++) total += noted(i) + bounds.lo * bounds.hi;
    return total;
}

[[noinline]] global i32 table_entry(in i32 n, in i32 k) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        if ((i & 1) != 0) total += table[k];
        total += i;
    }
    return total;
}

[[noinline]] global i32 rounds(in const struct span *s, in i32 count) {
    i32 total = 0;
    for (i32 r = 0; r < count; r++) {
        for (i32 i = 0; i < s->count; i++) total += s->items[i].value * (r + 1);
    }
    return total;
}

[[noinline]] global void inclusive_up(in i32 *t) {
    for (i32 i = 1; i <= 24; i++) t[i] = (t[i] - t[i + 31]) & 0x3fffffff;
}

[[noinline]] global void inclusive_down(in i32 *t) {
    for (i32 i = 24; i >= 1; i--) t[i + 31] = t[i + 31] + (t[i] >> 20) * 3;
}

[[noinline]] global u32 inclusive_bytes(in const u8 *b) {
    u32 total = 0u32;
    for (u8 i = 0u8; i <= 254u8; i++) total += (u32)b[i] * ((u32)i + 1u32);
    return total;
}

[[noinline]] global i32 guarded(in const struct span *s) {
    i32 total = 0;
    if (s->count > 0) {
        for (i32 i = 0; i < s->count; i++) total += s->items[i].value;
    }
    return total;
}

// Several values leave the loop, also when it does not run.
[[noinline]] global i32 extremes(in const struct span *s) {
    i32 low = 1000;
    i32 high = -1000;
    for (i32 i = 0; i < s->count; i++) {
        const i32 v = s->items[i].value;
        if (v < low) low = v;
        if (v > high) high = v;
    }
    return low * 10000 + high;
}

// Returns from inside the loop.
[[noinline]] global i32 find(in const struct span *s, in i32 key) {
    for (i32 i = 0; i < s->count; i++) {
        if (s->items[i].value == key) return i;
    }
    return -1;
}

[[noinline]] global f32 reach(in const struct fspan *s) {
    f32 r = 0.0f32;
    for (i32 i = 0; i < s->count; i++) {
        if (r < s->values[i]) r = s->values[i];
    }
    return r;
}

// A floating multiply that may trap runs before the load in each pass.
[[noinline]] global f32 scaled(in const f32 *factor, in const f32 *v, in i32 n) {
    f32 total = 0.0f32;
    for (i32 i = 0; i < n; i++) {
        total = total * 0.5f32;
        total = total + v[i] * *factor;
    }
    return total;
}

// Spins for an index outside the table: the call may not return.
[[noinline]] global void checked(in i32 k) {
    if (k < 0 || k >= 4) {
        for (;;) ticks = ticks + 1u32;
    }
}

// The local table's read at an index that the call checks keeps its place.
[[noinline]] global i32 after_check(in i32 n, in i32 k, in i32 seed) {
    i32 local_table[4];
    for (i32 i = 0; i < 4; i++) local_table[i] = seed + i;
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        checked(k);
        total += local_table[k];
    }
    return total;
}

// The weight can stay in a register for the entire loop.
[[noinline]] global f32 weight_with_room(in const f32 *values, in u32 count,
                                       in const f32 *weight) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < count; ++i) sum += values[i] * *weight;
    return sum;
}

// Ten distinct recurrences leave little room for a loop-lived weight.
[[noinline]] global f32 weight_under_pressure(in const f32 *values, in u32 count,
                                            in const f32 *weight) {
    f32 sum0 = 0.0f32, sum1 = 1.0f32, sum2 = 2.0f32, sum3 = 3.0f32, sum4 = 4.0f32;
    f32 sum5 = 5.0f32, sum6 = 6.0f32, sum7 = 7.0f32, sum8 = 8.0f32, sum9 = 9.0f32;
    for (u32 i = 0; i < count; ++i) {
        const f32 factor = *weight;
        sum0 += values[i * 10 + 0] * factor;
        sum1 += values[i * 10 + 1] * factor;
        sum2 += values[i * 10 + 2] * factor;
        sum3 += values[i * 10 + 3] * factor;
        sum4 += values[i * 10 + 4] * factor;
        sum5 += values[i * 10 + 5] * factor;
        sum6 += values[i * 10 + 6] * factor;
        sum7 += values[i * 10 + 7] * factor;
        sum8 += values[i * 10 + 8] * factor;
        sum9 += values[i * 10 + 9] * factor;
    }
    return sum0 + sum1 + sum2 + sum3 + sum4 + sum5 + sum6 + sum7 + sum8 + sum9;
}

// Live integer accumulators also occupy the registers that could home
// floating spills. Moving the weight by hand makes the loop spill.
[[noinline]] global f32 weight_at_spill_limit(in const f32 *x, in const u32 *y,
                                            in u32 count, in const f32 *weight) {
    f32 f0 = 0.0f32, f1 = 1.0f32, f2 = 2.0f32, f3 = 3.0f32;
    f32 f4 = 4.0f32, f5 = 5.0f32, f6 = 6.0f32, f7 = 7.0f32;
    f32 f8 = 8.0f32, f9 = 9.0f32, f10 = 10.0f32, f11 = 11.0f32;
    f32 f12 = 12.0f32;
    u32 acc0 = 0, acc1 = 1, acc2 = 2, acc3 = 3;
    u32 acc4 = 4, acc5 = 5, acc6 = 6, acc7 = 7;
    u32 acc8 = 8, acc9 = 9, acc10 = 10, acc11 = 11;
    u32 acc12 = 12, acc13 = 13, acc14 = 14, acc15 = 15;
    u32 acc16 = 16, acc17 = 17;
#ifdef TEST_FORCE_HOIST
    const f32 factor = *weight;
#endif
    for (u32 i = 0; i < count; ++i) {
#ifndef TEST_FORCE_HOIST
        const f32 factor = *weight;
#endif
        f0 += x[i * 13 + 0] * factor;
        f1 += x[i * 13 + 1] * factor;
        f2 += x[i * 13 + 2] * factor;
        f3 += x[i * 13 + 3] * factor;
        f4 += x[i * 13 + 4] * factor;
        f5 += x[i * 13 + 5] * factor;
        f6 += x[i * 13 + 6] * factor;
        f7 += x[i * 13 + 7] * factor;
        f8 += x[i * 13 + 8] * factor;
        f9 += x[i * 13 + 9] * factor;
        f10 += x[i * 13 + 10] * factor;
        f11 += x[i * 13 + 11] * factor;
        f12 += x[i * 13 + 12] * factor;
        acc0 += y[i * 18 + 0];
        acc1 += y[i * 18 + 1];
        acc2 += y[i * 18 + 2];
        acc3 += y[i * 18 + 3];
        acc4 += y[i * 18 + 4];
        acc5 += y[i * 18 + 5];
        acc6 += y[i * 18 + 6];
        acc7 += y[i * 18 + 7];
        acc8 += y[i * 18 + 8];
        acc9 += y[i * 18 + 9];
        acc10 += y[i * 18 + 10];
        acc11 += y[i * 18 + 11];
        acc12 += y[i * 18 + 12];
        acc13 += y[i * 18 + 13];
        acc14 += y[i * 18 + 14];
        acc15 += y[i * 18 + 15];
        acc16 += y[i * 18 + 16];
        acc17 += y[i * 18 + 17];
    }
    return f0 + f1 + f2 + f3 + f4 + f5 + f6 + f7 + f8 + f9 +
           f10 + f11 + f12 + (f32)(acc0 + acc1 + acc2 + acc3 + acc4 + acc5 +
               acc6 + acc7 + acc8 + acc9 + acc10 + acc11 + acc12 + acc13 +
               acc14 + acc15 + acc16 + acc17);
}

[[noinline]] global void fill() {
    for (i32 i = 0; i < 8; i++) {
        items[i].value = i * 3 - 5;
        items[i].flag = (i == 2 || i == 5) ? 1 : 0;
    }
    for (i32 i = 0; i < 56; i++) window[i] = i * 7 + 11;
    for (i32 i = 0; i < 256; i++) bytes[i] = (u8)(i * 37 + 5);
    for (i32 i = 0; i < 6; i++) weights[i] = (f32)(i * 5 % 7) - 2.5f32;
}

global u32 test_entry() {
    $::runtime(fill());
    broken = (i32 *)1uptr;
    primary.count = 8;
    primary.items = items;
    // -5 -2 1 4 7 10 13 16
    if ($::runtime(span_total(&primary)) != 44) return 1u32;
    empty.count = 0;
    empty.items = (struct item *)broken;
    if ($::runtime(span_total(&empty)) != 0) return 2u32;
    empty.count = -3;
    if ($::runtime(span_total(&empty)) != 0) return 3u32;
    struct span local = primary;
    if ($::runtime(shrinking(&local)) != 15 || local.count != 6) return 4u32;
    local = primary;
    unrelated = 0;
    if ($::runtime(other_pointer(&local, &unrelated)) != 44 || unrelated != -8) return 5u32;
    if ($::runtime(other_pointer(&local, &local.count)) != -2 || local.count != 4) return 6u32;
    local = primary;
    if ($::runtime(with_call(&local)) != 15 || local.count != 6) return 7u32;
    ticks = 0u32;
    if ($::runtime(with_volatile(&primary)) != 44 || ticks != 8u32) return 8u32;
    if ($::runtime(some_passes(broken, 6, -1)) != 15) return 9u32;
    if ($::runtime(some_passes(&table[5], 6, 3)) != 24) return 10u32;
    if ($::runtime(every_pass(broken, 0)) != 0) return 11u32;
    if ($::runtime(every_pass(broken, -4)) != 0) return 12u32;
    if ($::runtime(every_pass(&table[2], 5)) != 30) return 13u32;
    if ($::runtime(local_with_call(5, 3)) != 135) return 14u32;
    if ($::runtime(local_with_call(0, 3)) != 0) return 15u32;
    if ($::runtime(table_entry(7, 5)) != 48) return 16u32;
    if ($::runtime(table_entry(0, 5)) != 0) return 17u32;
    if ($::runtime(rounds(&primary, 3)) != 264) return 18u32;
    if ($::runtime(rounds(&empty, 3)) != 0) return 19u32;
    $::runtime(inclusive_up(window));
    if (window[0] != 11 || window[1] != 1073741607 || window[24] != 1073741607 ||
        window[25] != 186 || window[32] != 235) return 20u32;
    $::runtime(inclusive_down(window));
    if (window[31] != 228 || window[32] != 3304 || window[55] != 3465 ||
        window[24] != 1073741607) return 21u32;
    if ($::runtime(inclusive_bytes(bytes)) != 4198784u32) return 22u32;
    if ($::runtime(guarded(&primary)) != 44 || $::runtime(guarded(&empty)) != 0) return 23u32;
    if ($::runtime(extremes(&primary)) != -49984) return 24u32;
    if ($::runtime(extremes(&empty)) != 9999000) return 25u32;
    if ($::runtime(find(&primary, 7)) != 4 || $::runtime(find(&primary, 8)) != -1 ||
        $::runtime(find(&empty, 7)) != -1) return 26u32;
    fspan_values.count = 6;
    fspan_values.values = weights;
    if ($::runtime(reach(&fspan_values)) != 3.5f32) return 27u32;
    fspan_values.count = 0;
    fspan_values.values = (f32 *)broken;
    if ($::runtime(reach(&fspan_values)) != 0.0f32) return 28u32;
    if ($::runtime(scaled(&weights[1], weights, 6)) != 7.5390625f32) return 29u32;
    if ($::runtime(scaled((f32 *)broken, weights, 0)) != 0.0f32) return 30u32;
    if ($::runtime(after_check(3, 1, 10)) != 33 || $::runtime(after_check(0, 9, 10)) != 0)
        return 31u32;
    f32 values[20];
    for (u32 i = 0; i < 20u32; ++i) values[i] = (f32)(i + 1u32);
    f32 weight = 2.0f32;
    if ($::runtime(weight_with_room(values, 20, &weight)) != 420.0f32) return 32u32;
    if ($::runtime(weight_under_pressure(values, 2, &weight)) != 465.0f32) return 33u32;
    if ($::runtime(weight_under_pressure(values, 0, (f32 *)broken)) != 45.0f32)
        return 34u32;
    f32 samples[26];
    u32 counts[36];
    for (u32 i = 0; i < 26u32; ++i) samples[i] = 1.0f32;
    for (u32 i = 0; i < 36u32; ++i) counts[i] = 1u32;
    if ($::runtime(weight_at_spill_limit(samples, counts, 2, &weight)) != 319.0f32)
        return 35u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
