// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that only some paths use move down to those paths (-ftree-sink):
// integer chains used in one arm or received by a join from one arm,
// values used past early exits or after a loop, the limits of a range scan,
// and loads past stores and calls that do not write them. A load stays
// before a store or call that may write its bytes. test_entry returns zero
// when every result matches, and AArch64 calls it through test_main. It
// runs with -fno-eval-calls, so that the calls run.

global i32 calls;
global i32 table[8];
global i32 other[8];

[[noinline]] static void count(i32 k) { calls = calls + k; }

// Writes only through its argument.
[[noinline]] static void fill(i32 *cell) { *cell = 5; }

[[noinline]] static void bump() { table[2] = table[2] + 100; }

// A chain used only in the arm that calls.
[[noinline]] global i32 product_arm(i32 a, i32 b, i32 c) {
    i32 v = a * b + 7;
    i32 w = v ^ (a - b);
    if (c > 0) {
        count(1);
        return w;
    }
    return c;
}

// A value that the join receives from one arm only.
[[noinline]] global i32 joined(i32 a, i32 b, i32 c) {
    i32 v = (a << 3) - b;
    i32 r = 0;
    if (c != 0) {
        count(1);
        r = v;
    } else {
        count(2);
        r = a;
    }
    return r + 1;
}

// A value used only past two early exits.
[[noinline]] global i32 past_exits(in const i32 *v, i32 n, i32 k) {
    i32 t = v[0] * k + v[1];
    if (n < 2) return -1;
    if (v[n - 1] == k) return -2;
    return t;
}

// A product used after a loop that does not need it.
[[noinline]] global i32 after_loop(in const i32 *v, i32 n, i32 a, i32 b) {
    i32 t = a * b;
    i32 s = 0;
    for (i32 i = 0; i < n; i++) s += v[i];
    if (s > 10) {
        count(1);
        return t;
    }
    return s;
}

// The last element that passes, found after the loop from its index.
[[noinline]] global i32 last_passing(in const i32 *v, i32 n, i32 limit) {
    i32 found = -1;
    for (i32 i = 0; i < n; i++) {
        i32 scaled = v[i] * 3 - 1;
        if (scaled < limit) continue;
        found = i;
    }
    if (found < 0) return -1;
    return v[found] * 3 - 1;
}

struct span { f32 at; f32 reach; };

// The low limit is needed only when the high test passes.
[[noinline]] global i32 within(in const struct span *s, i32 n, f32 reach, f32 point) {
    i32 hits = 0;
    f32 low_reach = -reach;
    for (i32 i = 0; i < n; i++) {
        f32 high = reach + s[i].reach + 0.25f32;
        f32 low = low_reach - s[i].reach - 0.25f32;
        f32 d = point - s[i].at;
        if (d > high || d < low) continue;
        hits++;
    }
    return hits;
}

// The same with integers.
[[noinline]] global i32 within_int(in const i32 *at, in const i32 *reach, i32 n,
                                   i32 r, i32 point) {
    i32 hits = 0;
    i32 low_r = -r;
    for (i32 i = 0; i < n; i++) {
        i32 high = r + reach[i] + 3;
        i32 low = low_r - reach[i] - 3;
        i32 d = point - at[i];
        if (d > high || d < low) continue;
        hits++;
    }
    return hits;
}

// A load used only when c is zero, past a store to another object and a
// call that writes only a local.
[[noinline]] global i32 loaded_late(i32 i, i32 c) {
    i32 x = table[i & 7];
    other[(i + 1) & 7] = c;
    i32 local = 0;
    fill(&local);
    if (c != 0) {
        count(c);
        return local;
    }
    return x * 3 + local;
}

// The load reads the element before the store that may overwrite it.
[[noinline]] global i32 loaded_before_store(in const i32 *p, i32 *q, i32 c) {
    i32 x = *p;
    *q = 9;
    if (c != 0) {
        count(c);
        return 0;
    }
    return x;
}

// The load reads the element before the call that changes it.
[[noinline]] global i32 loaded_before_call(i32 c) {
    i32 x = table[2];
    bump();
    if (c != 0) {
        count(c);
        return 0;
    }
    return x;
}

// A load past a join of stores to another object.
[[noinline]] global i32 loaded_past_join(i32 a, i32 b) {
    i32 x = table[5];
    if (a > 0) {
        other[0] = a;
        other[2] = b;
    } else {
        other[1] = b;
        other[3] = a;
    }
    if (b > 0) {
        count(b);
        return 0;
    }
    return x + a;
}

global u32 test_entry() {
    i32 values[6] = {4, 9, 1, 7, 2, 5};
    for (i32 i = 0; i < 8; i++) {
        table[i] = 10 * i + 1;
        other[i] = 0;
    }
    calls = 0;
    if ($::runtime(product_arm(6, 5, 1)) != (37 ^ 1) || calls != 1) return 1u32;
    if ($::runtime(product_arm(6, 5, -3)) != -3 || calls != 1) return 2u32;
    if ($::runtime(joined(4, 3, 1)) != 30 || calls != 2) return 3u32;
    if ($::runtime(joined(4, 3, 0)) != 5 || calls != 4) return 4u32;
    if ($::runtime(past_exits(values, 6, 3)) != 21) return 5u32;
    if ($::runtime(past_exits(values, 1, 3)) != -1) return 6u32;
    if ($::runtime(past_exits(values, 6, 5)) != -2) return 7u32;
    calls = 0;
    if ($::runtime(after_loop(values, 6, 7, 8)) != 56 || calls != 1) return 8u32;
    if ($::runtime(after_loop(values, 2, 7, 8)) != 56 || calls != 2) return 9u32;
    if ($::runtime(after_loop(values, 1, 7, 8)) != 4 || calls != 2) return 10u32;
    if ($::runtime(last_passing(values, 6, 6)) != 14) return 11u32;
    if ($::runtime(last_passing(values, 6, 100)) != -1) return 12u32;
    if ($::runtime(last_passing(values, 3, 20)) != 26) return 13u32;
    struct span spans[5];
    spans[0].at = 1.0f32; spans[0].reach = 0.5f32;
    spans[1].at = 4.0f32; spans[1].reach = 0.5f32;
    spans[2].at = -2.0f32; spans[2].reach = 3.0f32;
    spans[3].at = 2.5f32; spans[3].reach = 0.0f32;
    spans[4].at = 9.0f32; spans[4].reach = 1.0f32;
    // |2 - at| <= 1 + reach + 0.25: spans 0, 2, and 3.
    if ($::runtime(within(spans, 5, 1.0f32, 2.0f32)) != 3) return 14u32;
    if ($::runtime(within(spans, 5, 0.0f32, 8.0f32)) != 1) return 15u32;
    i32 at[5] = {1, 4, -2, 3, 9};
    i32 reach[5] = {0, 1, 3, 0, 1};
    // |2 - at| <= 1 + reach + 3: all but the last.
    if ($::runtime(within_int(at, reach, 5, 1, 2)) != 4) return 16u32;
    if ($::runtime(within_int(at, reach, 5, 0, 9)) != 1) return 17u32;
    calls = 0;
    if ($::runtime(loaded_late(3, 0)) != 31 * 3 + 5 || other[4] != 0) return 18u32;
    if ($::runtime(loaded_late(4, 2)) != 5 || other[5] != 2 || calls != 2) return 19u32;
    i32 cell = 12;
    if ($::runtime(loaded_before_store(&cell, &cell, 0)) != 12 || cell != 9) return 20u32;
    cell = 13;
    i32 elsewhere = 0;
    if ($::runtime(loaded_before_store(&cell, &elsewhere, 0)) != 13 || elsewhere != 9) return 21u32;
    if ($::runtime(loaded_before_call(0)) != 21 || table[2] != 121) return 22u32;
    if ($::runtime(loaded_before_call(1)) != 0 || table[2] != 221) return 23u32;
    if ($::runtime(loaded_past_join(2, -1)) != 53 || other[0] != 2 || other[2] != -1) return 24u32;
    if ($::runtime(loaded_past_join(-2, -4)) != 49 || other[1] != -4 || other[3] != -2) return 25u32;
    if ($::runtime(loaded_past_join(1, 3)) != 0 || other[0] != 1 || other[2] != 3) return 26u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
