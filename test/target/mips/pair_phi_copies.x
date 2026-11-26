// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loop phis that exchange and rotate 64-bit values, which MIPS I and II keep
// in word pairs: the copies on the back edge read every value before they
// write one. test_entry returns zero when each checksum matches the one an
// independent C version of the functions computes, or the number of the
// first that differs. It runs with -fno-eval-calls, so that the calls run.

[[noinline]] global u32 opaque(in u32 value) { return value; }

static u64 mix(in u64 sum, in u64 value) { return sum * 31u64 + value; }

// Two exchanges on one edge.
[[noinline]] global u64 exchanged(in u32 n, in u64 x, in u64 y, in u64 z,
                                  in u64 w) {
    u64 a = x;
    u64 b = y;
    u64 c = z;
    u64 d = w;
    for (u32 k = 0u32; k < n; ++k) {
        u64 t = a;
        a = b;
        b = t;
        t = c;
        c = d;
        d = t;
    }
    return mix(mix(mix(mix(0u64, a), b), c), d);
}

// A rotation of three, and a copy of one of them.
[[noinline]] global u64 rotated(in u32 n, in u64 x, in u64 y, in u64 z) {
    u64 a = x;
    u64 b = y;
    u64 c = z;
    u64 last = 0u64;
    for (u32 k = 0u32; k < n; ++k) {
        const u64 t = a;
        last = a;
        a = b;
        b = c;
        c = t;
    }
    return mix(mix(mix(mix(0u64, a), b), c), last);
}

// A rotation with more live words than o32 has floating colors, and
// one whose values each occupy an even/odd floating pair on MIPS I.

[[noinline, runtime_only]] global T rotate_lanes<T>(in const T *p, in u32 n) {
    T x0 = p[0]; T x1 = p[1]; T x2 = p[2];
    T x3 = p[3]; T x4 = p[4]; T x5 = p[5];
    T x6 = p[6]; T x7 = p[7]; T x8 = p[8];
    T x9 = p[9]; T x10 = p[10]; T x11 = p[11];
    T x12 = p[12]; T x13 = p[13];
    for (u32 i = 0; i < n; ++i) {
        T first = x0;
        x0 = x1; x1 = x2; x2 = x3;
        x3 = x4; x4 = x5; x5 = x6;
        x6 = x7; x7 = x8; x8 = x9;
        x9 = x10; x10 = x11; x11 = x12;
        x12 = x13; x13 = first;
    }
    return (T)1 * x0 + (T)2 * x1 + (T)3 * x2 + (T)4 * x3 +
        (T)5 * x4 + (T)6 * x5 + (T)7 * x6 + (T)8 * x7 +
        (T)9 * x8 + (T)10 * x9 + (T)11 * x10 + (T)12 * x11 +
        (T)13 * x12 + (T)14 * x13;
}

global f32 single_inputs[14];
global f64 pair_inputs[14];

global u32 test_entry() {
    const u64 x = 0x0123456789abcdefu64;
    const u64 y = 0xfedcba9876543210u64;
    const u64 z = 0x00000001ffffffffu64;
    const u64 w = 0x8000000000000001u64;
    u64 sum = 0u64;
    for (u32 n = 0u32; n < opaque(7u32); ++n) {
        sum = mix(sum, $::runtime(exchanged(n, x, y, z, w)));
    }
    if (sum != 0x78b9969af3aa23f5u64) return 1u32;
    sum = 0u64;
    for (u32 n = 0u32; n < opaque(7u32); ++n) {
        sum = mix(sum, $::runtime(rotated(n, x, y, z)));
    }
    if (sum != 0xd602cfeb0b2db022u64) return 2u32;
    for (u32 i = 0u32; i < 14u32; ++i) single_inputs[i] = (f32)(i + 1u32);
    for (u32 i = 0u32; i < 14u32; ++i)
        pair_inputs[i] = (f64)(i + 1u32) + (f64)(i + 3u32) / 4294967296.0f64;
    for (u32 n = 0u32; n < opaque(16u32); ++n) {
        f32 singles = 0.0f32;
        f64 pairs = 0.0f64;
        for (u32 i = 0u32; i < 14u32; ++i)
            singles += (f32)(i + 1u32) * single_inputs[(i + n) % 14u32];
        for (u32 i = 0u32; i < 14u32; ++i)
            pairs += (f64)(i + 1u32) * pair_inputs[(i + n) % 14u32];
        if (rotate_lanes<f32>(single_inputs, n) != singles) return 3u32;
        if (rotate_lanes<f64>(pair_inputs, n) != pairs) return 4u32;
    }
    return 0u32;
}
