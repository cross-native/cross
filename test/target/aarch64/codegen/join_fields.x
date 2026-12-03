// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i16 limit_value(in i32 x) {
    if (x > 1023) return 1023i16;
    if (x < -1023) return -1023i16;
    return (i16)x;
}

[[noinline]] global i32 sum_limited(in const i32 *v, in u32 n) {
    i32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        const i16 bounded = limit_value(v[i]);
        sum += bounded;
    }
    return sum;
}

[[noinline]] global u32 insert_field(in u32 base, in u32 field) {
    return (base & 0xff801fffu32) | ((field & 1023u32) << 13);
}

[[noinline]] global u32 extract_field(in u32 data) {
    return (u32)(u8)(data >> 11);
}

[[noinline]] global u32 narrow_remainder(in u16 x, in i32 d) {
    return (u32)(u16)((i32)x % d);
}

[[noinline]] global u32 polynomial(in const u32 *v, in u32 n, in u32 seed) {
    for (u32 i = 0; i < n; ++i) seed = seed * 31u32 + v[i];
    return seed;
}

global i32 test_main() {
    const i32 x[7] = {-65539, -1024, -1023, 0, 1023, 1024, 65539};
    const i16 y[7] = {-1023, -1023, -1023, 0, 1023, 1023, 1023};
    for (u32 k = 0; k < 7u32; ++k) if (limit_value(x[k]) != y[k]) return 1;
    if (sum_limited(x, 7u32) != 0 || sum_limited(x, 2u32) != -2046) return 5;
    u32 base = 0x91a64537u32;
    for (u32 k = 0; k < 100u32; ++k) {
        base = base * 1664525u32 + 1013904223u32;
        const u32 field = base ^ 0x3a792fcbu32;
        const u32 result = insert_field(base, field);
        if ((result >> 13) % 1024u32 != field % 1024u32 ||
            result % 8192u32 != base % 8192u32 || (result >> 23) != (base >> 23)) return 2;
        if (extract_field(result) != (result / 2048u32) % 256u32) return 3;
    }
    if (narrow_remainder(65535, -257) != 0u32 || narrow_remainder(65534, 257) != 256u32)
        return 4;
    const u32 terms[3] = {7u32, 0xffffffffu32, 19u32};
    if (polynomial(terms, 3u32, 0xffffffffu32) != 0xffffa5dcu32) return 6;
    return 0;
}
