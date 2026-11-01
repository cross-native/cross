// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Results that one register carries, which leave through a copy to that
// register. test_entry returns zero when every result is right; it runs
// with -fno-eval-calls, so that the calls run.

[[noinline]] global u32 opaque(in u32 x) { return x; }

// A value that lives across a call.
[[noinline]] global u32 across(in u32 a) {
    const u32 t = a * 7u32;
    opaque(a);
    return t;
}
// A quotient and a remainder, which division leaves in the result register
// and beside it.
[[noinline]] global u32 quotient(in u32 a, in u32 b) { return a / b; }
[[noinline]] global u32 remainder(in u32 a, in u32 b) { return a % b; }
[[noinline]] global u64 second(in u64 a, in u64 b) { return b; }
[[noinline]] global f64 literal(in u32 a) { return a == 0u32 ? 2.5 : 0.0; }
[[noinline]] global f32 scaled(in f32 x, in f32 y) { return x * y + 1.0f32; }
[[noinline]] global u32 squares(in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += i * i;
    return sum;
}
[[noinline]] global bool positive(in i32 x) { return x > 0; }
[[noinline]] global i8 low(in u32 v) { return (i8)v; }
[[noinline]] global u32 *element(in u32 *p, in uptr i) { return &p[i]; }
// A call's result returned as is, also through a copy, which leaves as a
// tail call, and one used after the call.
[[noinline]] global u32 forward(in u32 a) { return opaque(a + 1u32); }
[[noinline]] global u32 expected(in u32 a) { return $::expect(opaque(a), 3u32); }
[[noinline]] global u32 used(in u32 a) { return opaque(a) + 1u32; }
// The Cross ABI places results as the C ABIs do.
[[abi("x"), noinline]] global u64 mixed(in u64 a, in u32 b) { return a ^ (u64)b; }
[[abi("x"), noinline]] global f64 halved(in f64 a) { return a * 0.5; }

global u32 test_entry() {
    u32 values[4] = {1u32, 2u32, 3u32, 4u32};
    if (across(3u32) != 21u32) return 1u32;
    if (quotient(47u32, 5u32) != 9u32) return 2u32;
    if (remainder(47u32, 5u32) != 2u32) return 3u32;
    if (second(1u64, 0x123456789u64) != 0x123456789u64) return 4u32;
    if (literal(0u32) != 2.5 || literal(1u32) != 0.0) return 5u32;
    if (scaled(1.5f32, 4.0f32) != 7.0f32) return 6u32;
    if (squares(5u32) != 30u32) return 7u32;
    if (!positive(3) || positive(-3)) return 8u32;
    if (low(0x1ffu32) != -1i8) return 9u32;
    if (*element(values, 2uptr) != 3u32) return 10u32;
    if (forward(4u32) != 5u32) return 11u32;
    if (expected(6u32) != 6u32) return 12u32;
    if (used(8u32) != 9u32) return 13u32;
    if (mixed(0xff00u64, 0x0ffu32) != 0xffffu64) return 14u32;
    if (halved(3.0) != 1.5) return 15u32;
    return 0u32;
}
