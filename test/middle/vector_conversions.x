// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void byte_scale(f32 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (f32)a[i] * (f32)0.0625;
}

// A short loop cannot fill even one input group. A complete group
// at the register boundary can still be cheaper than scalar peeling.
[[noinline]] global void short_convert(f32 *restrict d, const u8 *a) {
    for (uptr i = 0; i < 7; ++i) d[i] = (f32)a[i];
}

[[noinline]] global void block_convert(f32 *restrict d, const u8 *a) {
    for (uptr i = 0; i < 32; ++i) d[i] = (f32)a[i];
}

[[noinline]] global void signed_half_scale(f64 *d, const i16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (f64)a[i] * (f64)0.5;
}

[[noinline]] global void truncate_clipped(u8 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        f32 x = a[i] * (f32)1.5;
        x = x < (f32)0 ? (f32)0 : x;
        x = x > (f32)255 ? (f32)255 : x;
        d[i] = (u8)(i32)x;
    }
}

[[noinline]] global void signed_clipped(i16 *d, const f64 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        f64 x = a[i] > (f64)32767 ? (f64)32767 : a[i];
        d[i] = (i16)(x < (f64)-32768 ? (f64)-32768 : x);
    }
}

[[noinline]] global void unbounded_words(i32 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i32)a[i];
}

[[noinline]] global u32 sum_unsigned_casts(const f32 *a, uptr n) {
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) total += (u32)a[i];
    return total;
}

[[noinline, fp_exceptions(strict)]] global void strict_words(f32 *d, const i32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (f32)a[i];
}

[[noinline, fp_exceptions(maytrap)]] global void trapping_bytes(u8 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(a[i] < (f32)0 ? (f32)0 : a[i] > (f32)255 ? (f32)255 : a[i]);
}

[[noinline]] global f64 scaled_sum_cast(const f64 *a, uptr n, i32 factor) {
    f64 scale = (f64)factor;
    f64 sum = 0;
    for (uptr i = 0; i < n; ++i) sum += a[i] * 3.0 / (a[i] + scale);
    return sum;
}

static i32 check_conversions() {
    u8 u[132], rounded[132];
    i16 h[132], t[132];
    f32 x[132], y[132];
    f64 a[132], b[132];
    for (i32 i = 0; i < 132; ++i) {
        u[i] = (u8)(i * 29);
        h[i] = (i16)(601 * i - 32767);
        x[i] = i == 22 ? (f32)1.0e30 : (f32)(i * 31 - 177) * (f32)0.0625;
        a[i] = (f64)(i - 63) * (f64)557.625;
    }
    f64 expected = 0;
    for (uptr i = 0; i < 132; ++i)
        expected += a[i] * 3.0 / (a[i] + 19.0);
    if (scaled_sum_cast(a, 132, 19) != expected) return 115;
    block_convert(y, u);
    short_convert(y + 9, u + 3);
    for (uptr i = 0; i < 32; ++i)
        if (y[i] != (f32)u[i >= 9 && i < 16 ? i - 6 : i]) return 114;
    for (uptr n = 0; n <= 130; ++n) {
        byte_scale(y, u, n);
        u32 total = 0;
        for (uptr i = 0; i < n; ++i) total += u[i] / 16;
        if (sum_unsigned_casts(y, n) != total) return 116;
        signed_half_scale(b, h, n);
        truncate_clipped(rounded, x, n);
        signed_clipped(t, a, n);
        for (uptr i = 0; i < n; ++i) {
            if (y[i] != (f32)u[i] / (f32)16 || b[i] != (f64)h[i] / (f64)2) return 111;
            f32 v = x[i] * (f32)1.5;
            if (rounded[i] != (v < (f32)0 ? 0 : v > (f32)255 ? 255 : (i32)v)) return 112;
            if (t[i] != (a[i] < (f64)-32768 ? -32768 : a[i] > (f64)32767 ? 32767 : (i32)a[i])) return 113;
        }
    }
    return 0;
}
