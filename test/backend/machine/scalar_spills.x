// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("sysv_abi")]] u64 scalar_spill_clobber(in u64 value);

[[noinline]]
global f64 scalar_spill_pressure(in u64* output, in const u64* input,
                                 in const f64* weights, in uptr rounds, in u64 seed) {
    u64 a = seed;
    u64 b = seed ^ 0x73u64;
    u64 c = seed + 11u64;
    f64 x = weights[0];
    f64 y = weights[1];
    f64 z = weights[2];
    for (uptr n = 0; n < rounds; ++n) {
        const u64 data = input[(n + b) & 15u64];
        const u64 next = scalar_spill_clobber(data + a);
        output[n] = next ^ a ^ b ^ c;
        a = b;
        b = c;
        c = next;
        const f64 prior = x;
        x = y;
        y = z;
        z = prior + (f64)(next & 15u64);
    }
    return x + y + z + (f64)((a ^ b ^ c) & 255u64);
}

[[noinline]]
global u64 scalar_spill_dispatch(in u64 value, in const u64* input) {
    label destinations[2] = {scalar_spill_dispatch::add, scalar_spill_dispatch::mix};
    goto destinations[value & 1u64];
add:
    return value + input[(value >> 1) & 15u64];
mix:
    return value ^ input[(value >> 1) & 15u64];
}

[[noinline]]
global i64 scalar_spill_compare_cast(in i64 lhs, in i64 rhs, in i16 yes, in i16 no,
                                    in f64 x, in f64 y) {
    const i16 selected = lhs < rhs ? yes : no;
    return (i64)selected + (i64)(x == y) * 65536i64;
}

[[noinline]]
global f64 scalar_spill_float_select(in f64 x, in f64 y, in f64 yes, in f64 no) {
    return x < y ? (f64)(f32)yes : no;
}

[[noinline]]
global f64 scalar_spill_contract(in f64 lhs, in f64 rhs, in f64 addend) {
    return lhs * rhs + addend;
}

[[noinline]]
global u64 scalar_spill_unsigned_roundtrip(in u64 input) {
    return (u64)(f64)input;
}
