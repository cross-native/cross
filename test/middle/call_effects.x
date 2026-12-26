// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A call writes only what its callee may write (-fipa-modref): loads stay
// known across calls that cannot change their bytes and leave loops whose
// calls cannot write them, and a local whose address reaches only calls that
// do not keep it is out of reach of other calls. The calls that may write a
// location keep its loads: a callee that writes an object, writes through a
// pointer it is given, keeps a pointer, calls itself, or calls through a
// pointer. A pointer argument never points into the function's own locals.
// A call also writes its out cells and its record result. test_entry returns
// zero when every result matches, and AArch64 calls it through test_main. It
// runs with -fno-eval-calls, so that the calls run.

struct holder { i32 *data; i32 count; };
struct pair { i32 first; i32 second; };

global i32 limit;
global i32 bumps;
global i32 *kept;
global volatile u32 port;
global i32 depth_hits;
global i32 values[4];
global i32 (*hook)(i32);

// Calls containing an explicit machine instruction must remain distinct.
[[noinline]] global u32 read_with_nop(u32 *p) {
    $::_nop();
    return *p;
}

global u32 read_twice(u32 *p) {
    return read_with_nop(p) + read_with_nop(p);
}

// Writes only through its argument.
[[noinline]] static void bump(i32 *p) { *p = *p + 1; }
// Writes through its argument and an object.
[[noinline]] static void bump_counted(i32 *p) {
    *p = *p + 1;
    bumps = bumps + 1;
}
[[noinline]] static void bump_indexed(i32 index) {
    bump_counted(&values[index & 3]);
}
// Keeps its argument; the next writes through what it kept.
[[noinline]] static void keep(i32 *p) { kept = p; }
[[noinline]] static void poke(i32 k) {
    if (k == 2) kept[1] = 40;
}
// Fills an array without keeping it.
[[noinline]] static void fill(i32 *v, i32 n) {
    for (i32 i = 0; i < n; i++) v[i] = 3 * i + 1;
}
[[noinline]] static i32 doubled(i32 k) { return 2 * k; }
[[noinline]] static i32 drain(i32 k) {
    limit = limit - 1;
    return k;
}
// Calls itself; the innermost call writes an object.
[[noinline]] static void walk(i32 k) {
    if (k > 0) walk(k - 1);
    else depth_hits = depth_hits + 1;
}
[[noinline]] static i32 through_hook(i32 k) { return hook(k); }
[[noinline]] static i32 lower_limit(i32 k) {
    limit = limit - 2;
    return k;
}
[[noinline]] static void signal(i32 k) { port = (u32)k; }
[[noinline]] static void publish() {
    $::atomic_signal_fence($::memory::release);
}
[[weak]] [[noinline]] global void weak_bump(i32 *p) { *p = *p + 1; }
[[noinline]] static void produce(out i32 result) { result = 7; }
[[noinline]] static struct pair make(i32 k) {
    struct pair p;
    p.first = k;
    p.second = 2 * k;
    return p;
}

// `bump` cannot write `limit`, so the loop reads it once.
[[noinline]] global i32 below_limit(i32 n) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        if (i < limit) bump(&total);
    }
    return total;
}

// `bump_counted` writes `bumps`.
[[noinline]] global i32 counted(i32 n) {
    i32 total = 0;
    i32 seen = 0;
    for (i32 i = 0; i < n; i++) {
        seen += bumps;
        bump_counted(&total);
    }
    return seen * 100 + total;
}

// `bump` writes `limit` through its argument.
[[noinline]] global i32 limit_through_argument(i32 n) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += limit;
        bump(&limit);
    }
    return total;
}

// The transitive stores reach values and bumps, so limit leaves the loop
// and a second read forwards across the call.
[[noinline]] global i32 distinct_loop(i32 n) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += limit;
        bump_indexed(i);
    }
    return total;
}

[[noinline]] global i32 distinct_forward(i32 i) {
    i32 before = limit;
    bump_indexed(i);
    return before + limit;
}

[[noinline]] global i32 unknown_forward(i32 i) {
    i32 before = values[1];
    poke(i);
    return before + values[1];
}

// The array's address reaches only `fill`, which does not keep it, so
// `doubled` cannot change it.
[[noinline]] global i32 local_scan(i32 n) {
    i32 c[4];
    fill(c, 4);
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        if (i < c[1]) s += doubled(i);
    }
    return s + c[1];
}

// `keep` keeps the array's address, so `poke` may change it.
[[noinline]] global i32 kept_scan(i32 n) {
    i32 c[4];
    c[0] = 0;
    c[1] = 5;
    c[2] = 0;
    c[3] = 0;
    keep(c);
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        s += c[1];
        poke(i);
    }
    return s;
}

// The pointer argument cannot point into `local`, so the stores to it leave
// `h->data` known.
[[noinline]] global i32 parameter_and_local(in const struct holder *h) {
    i32 local[3];
    local[0] = h->data[0] + 1;
    local[1] = h->data[1] + 2;
    local[2] = h->data[2] + 3;
    keep(local);
    poke(2);
    return local[0] + local[1] + local[2] + h->count;
}

// `drain` writes `limit` and returns.
[[noinline]] global i32 drained(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        i32 before = limit;
        s += before + drain(i);
    }
    return s;
}

[[noinline]] global i32 recursive(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        s += depth_hits;
        walk(2);
    }
    return s;
}

[[noinline]] global i32 indirect(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        i32 before = limit;
        s += before + through_hook(i);
    }
    return s;
}

// Calls with volatile accesses or fences, and a weak callee whose body the
// link may replace, keep the loads of the loop.
[[noinline]] global i32 volatile_callee(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        s += limit;
        signal(i);
    }
    return s;
}

[[noinline]] global i32 atomic_callee(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        s += limit;
        publish();
    }
    return s;
}

[[noinline]] global i32 weak_callee(i32 n) {
    i32 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += limit;
        weak_bump(&values[0]);
    }
    return total;
}

[[noinline]] global i32 out_cell(i32 k) {
    i32 x = k;
    i32 before = x;
    produce(x);
    return before * 10 + x;
}

[[noinline]] global i32 record_results(i32 n) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        struct pair p = make(i);
        s += p.first + p.second;
    }
    return s;
}

global u32 test_entry() {
    limit = 3;
    if ($::runtime(below_limit(6)) != 3) return 1u32;
    bumps = 0;
    if ($::runtime(counted(4)) != 604) return 2u32;
    limit = 5;
    if ($::runtime(limit_through_argument(3)) != 18 || limit != 8) return 3u32;
    values[0] = 0;
    values[1] = 3;
    bumps = 0;
    if ($::runtime(distinct_loop(2)) != 16 || values[1] != 4 || bumps != 2) return 15u32;
    if ($::runtime(distinct_forward(1)) != 16 || values[1] != 5 || bumps != 3) return 16u32;
    keep(values);
    if ($::runtime(unknown_forward(2)) != 45 || values[1] != 40) return 17u32;
    if ($::runtime(local_scan(6)) != 16) return 4u32;
    if ($::runtime(kept_scan(5)) != 95) return 5u32;
    values[0] = 1;
    values[1] = 2;
    values[2] = 3;
    struct holder h;
    h.data = values;
    h.count = 100;
    if ($::runtime(parameter_and_local(&h)) != 2 + 40 + 6 + 100) return 6u32;
    limit = 10;
    if ($::runtime(drained(3)) != 10 + 9 + 1 + 8 + 2 || limit != 7) return 7u32;
    depth_hits = 0;
    if ($::runtime(recursive(4)) != 6 || depth_hits != 4) return 8u32;
    hook = lower_limit;
    limit = 20;
    if ($::runtime(indirect(3)) != 20 + 18 + 1 + 16 + 2 || limit != 14) return 9u32;
    limit = 4;
    if ($::runtime(volatile_callee(3)) != 12 || port != 2u32) return 10u32;
    if ($::runtime(atomic_callee(3)) != 12) return 11u32;
    values[0] = 0;
    if ($::runtime(weak_callee(3)) != 12 || values[0] != 3) return 12u32;
    if ($::runtime(out_cell(3)) != 37) return 13u32;
    if ($::runtime(record_results(4)) != 18) return 14u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
