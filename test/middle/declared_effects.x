// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 counter;
static i32 other;
static i32 history;

[[effects(none), noinline]]
global i32 triple(i32 x) { return x * 3; }

[[effects(reads), noinline]]
global i32 offset(i32 x) { return counter + x; }

[[effects(reads(arguments)), noinline]]
global i32 sample(i32 *p) { return *p; }

[[effects(reads(arguments), writes(arguments)), noinline]]
global void bump(i32 *p) { *p += 1; }

static i32 tick(i32 x) {
    history = history * 10 + x;
    return x;
}

static i32 bias = 7;

static $::meta::tokens simplify($::meta::call site) {
    if (!$::meta::argument_is_constant(site, 2)) return $::quote {};
    $::meta::tokens a = $::meta::argument(site, 0);
    $::meta::tokens b = $::meta::argument(site, 1);
    if ($::meta::argument_integer(site, 2) == 4)
        return $::quote { $::unquote(b) + $::unquote(b) + bias };
    return $::quote { combine($::unquote(a), $::unquote(b), 5) + 1 };
}

[[expand(simplify)]]
static i32 combine(i32 a, i32 b, i32 c) { return a + b + c; }

[[noinline]]
global i32 evaluate(i32 n) {
    i32 bias = 99;
    history = 0;
    i32 value = combine(tick(1), tick(2), sizeof(i32));
    if (history != 12 || value != 11 || bias != 99) return 1;
    if (combine(tick(3), tick(4), n) != 7 + n || history != 1234) return 2;
    if (combine(2, 3, 1) != 11) return 3;
    return 0;
}

[[noinline]]
static i32 consume(i32 *p) { return *p + counter; }

[[noinline]]
static i32 sink(i32 *guard) {
    i32 local = 3333;
    i32 k = sample(guard);
    if (k) return consume(&local);
    return 21;
}

global u32 test_entry() {
    counter = 5;
    other = 6;
    i32 first = offset(1);
    i32 before = sample(&counter);
    bump(&other);
    if (first != 6 || sample(&counter) != before || other != 7) return 1u32;
    bump(&counter);
    if (offset(1) == first || sample(&counter) == before) return 2u32;
    if (triple(other) + triple(other) != 42) return 3u32;
    counter = 11;
    i32 mid = sample(&other);
    counter = 12;
    if (mid != 7 || counter != 12) return 4u32;
    if (sink(&other) != 3345) return 5u32;
    other = 0;
    if (sink(&other) != 21) return 6u32;
    triple(tick(1));
    offset(tick(2));
    sample(&other);
    if (history != 12) return 7u32;
    return (u32)evaluate(4);
}

global u32 test_main() { return test_entry(); }
