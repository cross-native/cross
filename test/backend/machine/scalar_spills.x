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
