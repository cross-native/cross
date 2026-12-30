// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A double that two arms load or compute, joined in one register.
[[noinline]] global f64 joined(in u32 c, const f64 *a, const f64 *b) {
    f64 x;
    if (c != 0u32) x = *a;
    else x = (f64)c;
    return x * *b;
}

// Every join of the loop exchanges the values.
[[noinline]] global f64 exchanged(in f64 a, in f64 b, in f32 s, in f32 t, in u32 n) {
    while (n != 0u32) {
        const f64 last = a;
        a = b;
        b = last;
        const f32 single = s;
        s = t;
        t = single;
        n = n - 1u32;
    }
    return a * 8.0f64 + b * 4.0f64 + (f64)s * 2.0f64 + (f64)t;
}

[[noinline, runtime_only]] global f64 twice(in f64 x) { return x + x; }

[[noinline]] global f64 kept(in f64 a, in f64 b, in f64 c) { return twice(a) * b + twice(c) * a; }
[[noinline]] global f32 kept_single(in f32 a, in f32 b) { return twice((f64)a) > 0.0f64 ? a : b; }

[[noinline]] global void rounded(i32 *o, const f32 *p, const f32 *q, in u32 n) {
    for (u32 i = 0u32; i < n; i = i + 1u32) {
        const f32 v = p[i] * q[i];
        o[i] = (i32)(v < 0.0f32 ? v - 0.5f32 : v + 0.5f32);
    }
}

[[noinline]] global f32 clamped(in f32 v, in f32 low, in f32 high) {
    if (v < low) v = low;
    if (v > high) v = high;
    return v;
}

[[noinline]] global u32 positive(in f64 v) { return 0.0f64 < v ? 5u32 : 9u32; }

[[noinline]] global f32 constants(in f32 v) { return (v * 0.29900f32 + 2.5f32) * 1.0e10f32; }

[[noinline]] global void mixed(const u8 *d, f32 *y, f32 *u, f32 *v, in u32 n) {
    for (u32 i = 0u32; i < n; i = i + 1u32) {
        const f32 r = (f32)(u32)d[4u32 * i];
        const f32 g = (f32)(u32)d[4u32 * i + 1u32];
        const f32 b = (f32)(u32)d[4u32 * i + 2u32];
        y[i] = 0.29900f32 * r + 0.58700f32 * g + 0.11400f32 * b - 128.0f32;
        u[i] = -0.16874f32 * r - 0.33126f32 * g + 0.50000f32 * b;
        v[i] = 0.50000f32 * r - 0.41869f32 * g - 0.08131f32 * b;
    }
}

struct Far { u32 pad[4597]; u32 x; u32 y; u16 h; i16 g; f32 f; f64 d; u8 b; i8 c; };
static struct Far far;

[[noinline]] global u32 far_words(const struct Far *p) { return p->x + p->y; }
[[noinline]] global f64 far_values(struct Far *p) {
    p->y = p->x + (u32)p->h + (u32)p->b;
    p->f = p->f + 1.0f32;
    return p->d + (f64)p->f + (f64)((i32)p->g + (i32)p->c);
}

[[noinline, runtime_only]] global u32 next(in u32 x) { return x + 1u32; }
[[noinline]] global u32 padded(in u32 a) { return next(a) * 3u32; }

[[noinline, runtime_only]] global i64 signed_value(in f64 x) { return (i64)x; }
[[noinline, runtime_only]] global u64 unsigned_value(in f64 x) { return (u64)x; }
[[noinline, runtime_only]] global f64 rounded_value(in i64 x) { return (f64)x; }

global i32 test_main() {
    f64 a = 6.0f64;
    f64 b = 7.0f64;
    if (joined(1u32, &a, &b) != 42.0f64 || joined(0u32, &a, &b) != 0.0f64) return 1;
    if (exchanged(1.0f64, 2.0f64, 3.0f32, 5.0f32, 0u32) != 27.0f64) return 2;
    if (exchanged(1.0f64, 2.0f64, 3.0f32, 5.0f32, 7u32) != 33.0f64) return 3;
    if (kept(1.5f64, 2.0f64, 3.0f64) != 15.0f64) return 4;
    if (kept_single(2.0f32, 3.0f32) != 2.0f32 || kept_single(-2.0f32, 3.0f32) != 3.0f32) return 5;
    f32 p[6] = { 1.0f32, -1.0f32, 2.5f32, -2.5f32, 0.25f32, -0.25f32 };
    f32 q[6] = { 3.0f32, 3.0f32, 1.0f32, 1.0f32, 1.0f32, 1.0f32 };
    i32 o[6];
    i32 want[6] = { 3, -3, 3, -3, 0, 0 };
    rounded(o, p, q, 6u32);
    for (u32 i = 0u32; i < 6u32; i = i + 1u32) if (o[i] != want[i]) return 6;
    if (clamped(-1.0f32, 0.0f32, 9.0f32) != 0.0f32 || clamped(10.0f32, 0.0f32, 9.0f32) != 9.0f32 ||
        clamped(4.0f32, 0.0f32, 9.0f32) != 4.0f32) return 7;
    const f64 zero = b - 7.0f64;
    const f64 nan = zero / zero;
    if (positive(a) != 5u32 || positive(-a) != 9u32 || positive(zero) != 9u32 || positive(nan) != 9u32) return 8;
    const f32 scaled = constants(1.0f32);
    if (scaled < 2.798e10f32 || scaled > 2.800e10f32) return 9;
    u8 d[8] = { 10u8, 20u8, 30u8, 0u8, 200u8, 100u8, 50u8, 0u8 };
    f32 y[2];
    f32 u[2];
    f32 v[2];
    mixed(d, y, u, v, 2u32);
    if (y[0] < -109.86f32 || y[0] > -109.84f32 || u[0] < 6.68f32 || u[0] > 6.69f32 ||
        v[0] < -5.82f32 || v[0] > -5.81f32 || v[1] < 54.06f32 || v[1] > 54.07f32) return 10;
    far.x = 40u32;
    far.h = 1u16;
    far.b = 1u8;
    far.c = (i8)-3;
    far.g = (i16)-4;
    far.f = 0.5f32;
    far.d = 10.0f64;
    if (far_values(&far) != 4.5f64 || far_words(&far) != 82u32) return 11;
    if (padded(4u32) != 15u32) return 12;
    if (signed_value(-0.0f64) || signed_value(-0.9999999999999999f64) ||
        signed_value(1.0e-300f64) || signed_value(-1.5f64) != -1i64) return 13;
    if (signed_value(4294967295.75f64) != 4294967295i64 ||
        signed_value(-4294967296.5f64) != -4294967296i64 ||
        signed_value(-4294967297.75f64) != -4294967297i64) return 14;
    if (signed_value(-9223372036854775808.0f64) != (-9223372036854775807i64 - 1i64) ||
        signed_value(9223372036854774784.0f64) != 9223372036854774784i64 ||
        unsigned_value(18446744073709549568.0f64) != 18446744073709549568u64) return 15;
    if (rounded_value(9007199254740993i64) != 9007199254740992.0f64 ||
        rounded_value(-9007199254740995i64) != -9007199254740996.0f64) return 16;
    if (signed_value(2147483647.75f64) != 2147483647i64 ||
        signed_value(2147483648.5f64) != 2147483648i64 ||
        signed_value(-2147483648.5f64) != -2147483648i64 ||
        unsigned_value(2147483648.5f64) != 2147483648u64) return 17;
    return 0;
}
