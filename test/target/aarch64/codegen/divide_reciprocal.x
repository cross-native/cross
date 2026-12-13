// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 quotient_word(in u32 value) {
    return (value ^ 2380791339u32) / 37u32;
}

[[noinline, runtime_only]]
global u32 remainder_half(in u32 value) {
    return (value & 65535u32) % 100u32;
}

[[noinline, runtime_only]]
global u64 remainder_wide(in u32 value) {
    return (u64)value % 7u64;
}

// A high word followed by MSUB need not compute a remainder.
[[noinline, runtime_only]]
global u32 different_factors(in u32 value) {
    u32 x = value & 65535u32;
    u32 d = 99u32;
    return x - (x / 100u32) * d;
}

[[noinline, runtime_only]]
global u32 remainder_variable(in u32 value, in u32 divisor) {
    return value % divisor;
}

[[noinline, runtime_only]]
global u32 quotient_variable(in u32 value, in u32 divisor) {
    return value / divisor;
}

global u32 test_main() {
    u32 value = 0u32;
    for (u32 i = 0u32; i <= 65535u32; ++i) {
        if (remainder_half(i) != remainder_variable(i, 100u32)) return 1u32;
        if (quotient_word(value) != quotient_variable(value ^ 2380791339u32, 37u32)) return 2u32;
        if (remainder_wide(value) != (u64)remainder_variable(value, 7u32)) return 3u32;
        value = value * 1664525u32 + 1013904223u32;
    }
    if (quotient_word(1914175956u32) != 116080197u32) return 4u32;
    if (remainder_wide(4294967295u32) != 3u64) return 5u32;
    if (different_factors(99u32) != 99u32) return 6u32;
    return 0u32;
}
