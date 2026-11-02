// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The GCC unit for call_pressure.x, which it joins under -DGCC_CALLER. Its
// loop keeps more values across the calls to pressure than s0-s7 hold, so
// that GCC keeps one of them in $fp, which pressure must preserve.

typedef unsigned u32;
typedef short i16;

u32 pressure(const i16 *data, u32 count);
u32 call_pressure_failures(void);
extern i16 samples[66];

static u32 c_calls_cross(void) {
    u32 a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7, h = 8, i = 9;
    for (u32 k = 0; k < 4; ++k) {
        u32 r = pressure(samples, 8 + k);
        a += r;
        b ^= a + k;
        c += b;
        d ^= c;
        e += d;
        f ^= e;
        g += f;
        h ^= g;
        i += h;
    }
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h ^ i;
}

u32 test_entry(void) {
    return (c_calls_cross() != 0xffffca8fu) + call_pressure_failures();
}
