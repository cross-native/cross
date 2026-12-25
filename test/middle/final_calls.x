// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Nothing follows a call of a function without a path to a return, whether or
// not a declaration says so.

static u32 reported;
[[noinline]] global void report(in u32 code) { reported = reported * 10u32 + code; }

// None of these returns: an endless loop, a call of one, one call or another.
[[noinline]] static u32 halt(in u32 code) {
    report(code);
    for (;;) report(0u32);
}
[[noinline]] static u32 fail(in u32 code, in bool twice) {
    if (twice) report(code);
    return halt(code) + 1u32;
}
[[noinline]] static u32 reject(in u32 value) {
    if (value > 100u32) return fail(1u32, (bool)1);
    return fail(2u32, (bool)0);
}

// The value need not survive the call, and no code goes on after it.
[[noinline]] global u32 checked(in u32 value) {
    if (value > 50u32) reject(value);
    return value * 3u32 + 1u32;
}
[[noinline]] global u32 merged(in u32 value, in bool strict) {
    u32 result = value;
    if (strict) {
        if (value > 9u32) result = reject(value) * 7u32;
        else result += 2u32;
    }
    return result ^ 5u32;
}

// This one returns on one path.
[[noinline]] static u32 maybe(in u32 value) {
    if (value == 0u32) return 8u32;
    return halt(value);
}
[[noinline]] global u32 returning(in u32 value) { return maybe(value) + value; }

// A definition that another may replace says nothing about the call.
[[noinline, weak]] global u32 replaceable(in u32 value) { return halt(value); }
[[noinline]] global u32 calls_replaceable(in u32 value) { return replaceable(value) + 40u32; }

// Two functions that only call each other never return either.
[[noinline]] static u32 ping(in u32 n);
[[noinline]] static u32 pong(in u32 n) { report(n); return ping(n + 1u32) + 1u32; }
[[noinline]] static u32 ping(in u32 n) { return pong(n + 1u32) + 1u32; }
[[noinline]] global u32 rally(in u32 n) { if (n > 90u32) return ping(n) + 60u32; return n; }

global i32 test_entry() {
    if (checked(3u32) != 10u32 || checked(50u32) != 151u32) return 1;
    if (merged(4u32, (bool)1) != 3u32 || merged(20u32, (bool)0) != 17u32) return 2;
    if (returning(0u32) != 8u32) return 3;
    if (rally(7u32) != 7u32 || reported != 0u32) return 4;
    return 0;
}
global i32 test_main() { return test_entry(); }
