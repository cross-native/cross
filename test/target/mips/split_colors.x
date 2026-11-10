// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that cross the calls of a loop, which keep the preserved
// registers, and one call that changes all the s-registers. test_entry
// returns zero when every result matches values computed independently;
// split_colors.cmake checks that the values keep preserved registers stored
// and reloaded around that one call, so that the loop reloads nothing.

global u32 opaque_calls = 0u32;

// Another definition may replace a weak one, so calls of opaque change
// every register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 opaque(in u32 value) {
    opaque_calls += 1u32;
    return value * 2654435761u32 + 1u32;
}

// Writes every s-register.
[[naked, clobber("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t0", "t1")]]
global u32 scramble(in u32 value "a0") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    register u32 r0 "s0";
    register u32 r1 "s1";
    register u32 r2 "s2";
    register u32 r3 "s3";
    register u32 r4 "s4";
    register u32 r5 "s5";
    register u32 r6 "s6";
    register u32 r7 "s7";
    r0 = value ^ 0x11111111u32;
    r1 = value ^ 0x22222222u32;
    r2 = value ^ 0x33333333u32;
    r3 = value ^ 0x44444444u32;
    r4 = value ^ 0x55555555u32;
    r5 = value ^ 0x66666666u32;
    r6 = value ^ 0x77777777u32;
    r7 = value ^ 0x88888888u32;
    result = (r0 + r1) ^ (r2 + r3) ^ (r4 + r5) ^ (r6 + r7);
    $::_jr(link);
}

[[noinline, runtime_only]]
global u32 crossing(in u32 seed, in u32 count) {
    u32 kept = seed * 2246822519u32;
    u32 other = seed ^ 0x85ebca6bu32;
    u32 total = seed;
    for (u32 k = 0u32; k < count; ++k) {
        total = total + opaque(total + k);
    }
    total = total ^ scramble(total);
    return total + kept * other;
}

global i32 test_entry() {
    if (crossing(7u32, 5u32) != 0xbc4716f5u32) return 1;
    if (crossing(0x9e3779b9u32, 12u32) != 0x5ed2eb80u32) return 2;
    if (crossing(3u32, 0u32) != 0x6b5b730bu32 || opaque_calls != 17u32) return 3;
    return 0;
}
