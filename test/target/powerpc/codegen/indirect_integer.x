// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C ABIs place the second argument copy's address on the stack.
[[noinline, runtime_only]]
global u128 combine(u128 x, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u128 y) {
    x += y;
    return x ^ (u128)(a + b + c + d + e + f);
}

[[noinline, runtime_only]]
global i128 negate(i128 n) { return -n; }

[[noinline, runtime_only]]
global u128 complement(u128 n) { return ~n; }

global i32 test() {
    u128 x = 0x112233445566778899aabbccffffffffu128;
    u128 y = 0x22334455667788990000000000000001u128;
    u128 sum = combine(x, 1, 2, 3, 4, 5, 6, y);
    if (sum != 0x33557799bbde002199aabbcd00000015u128) return 1;
    if (x != 0x112233445566778899aabbccffffffffu128) return 2;
    if (negate((i128)y) != -(i128)y) return 3;
    if (complement((u128)negate((i128)y)) != y - 1) return 4;
    return 0;
}
