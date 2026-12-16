// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 mix(in u64 x, in u64 y) { return x * 5u64 + y; }

// Only the first setup can reuse the incoming x0.
global u64 twice(in u64 x) {
    u64 a = mix(x, 17u64);
    return mix(x, a) + x;
}

global u64 choose(in u64 x, in u64 y) {
    return mix(x, x < y ? y : x) + x;
}

global u64 branch(in u64 x, in u64 y) {
    if (y == 3u64) return mix(x, 17u64) + x;
    return mix(x + 1u64, y) + x;
}

global u64 merge(in u64 x, in u64 y) {
    u64 v;
    if (x < y) v = mix(x, 53u64);
    else v = mix(y, 41u64);
    return mix(v, 3u64) + v;
}

// Writing w0 changes the upper half even if the low word stays the same.
[[naked, clobber("x9")]]
global u64 clear_high(u64 x "x0") -> "x0" {
    register u64 saved "x9";
    saved = x;
    x = (u64)(u32)x;
    x = saved;
    $::_ret();
}

[[naked, clobber("x9")]]
global u64 reverse_bits(u64 x "x0") -> "x0" {
    register u64 saved "x9";
    saved = x;
    $::_rbit(x, x);
    x = saved;
    $::_ret();
}

// The third argument uses x1 and the result uses x19.
[[abi("pinned")]]
global u64 fixed_mix(in u64 x, in u64 y, in u64 z) { return x + y + z; }

[[abi("pinned")]]
global u64 fixed_twice(in u64 a, in u64 b, in u64 x) {
    u64 t = fixed_mix(a, 17u64, x);
    return fixed_mix(t, b, x) + x;
}

global i32 test_main() {
    if (twice(7u64) != 94u64) return 1;
    if (choose(3u64, 9u64) != 27u64 || choose(9u64, 3u64) != 63u64) return 2;
    if (merge(2u64, 8u64) != 381u64 || merge(8u64, 2u64) != 309u64) return 3;
    u64 bits = 0x13579bdf2468ace0u64;
    if (clear_high(bits) != bits || reverse_bits(bits) != bits) return 4;
    if (fixed_twice(2u64, 4u64, 9u64) != 50u64) return 5;
    if (branch(9u64, 3u64) != 71u64 || branch(9u64, 2u64) != 61u64) return 6;
    return 0;
}
