// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Independent scalar trees can look profitable to pack after vector
// legalization. Advanced SIMD lacks f64 arithmetic and f32 division.
[[noinline, runtime_only]] global f64 doubles(f64 a, f64 b, f64 c, f64 d) {
    return (a*b + a*b*b + a*b*b*b) + (c*d + c*d*d + c*d*d*d);
}

[[noinline, runtime_only]] global f32 quotients(f32 a, f32 b, f32 c, f32 d) {
    return (a/b + a*b) + (c/d + c*d);
}

[[noinline]] global void scale(i32 *a, u32 *b, f32 k) {
    for (i32 i = 0; i < 16; ++i) a[i] = (i32)((f32)a[i]*k);
    for (i32 i = 0; i < 16; ++i) b[i] = (u32)((f32)b[i]*k);
}

[[noinline]] global void columns(f32 *p, i32 pitch) {
    for (i32 i = 0; i < 8; ++i) {
        f32 a = p[i], b = p[i+pitch], c = p[i+2*pitch];
        p[i] = a + b;
        p[i+pitch] = b - c;
        p[i+2*pitch] = c + a;
    }
}

[[noinline]] global i32 planes(const u8 *x, i32 base, i32 width, i32 stride) {
    f32 a[8], b[8];
    i32 j = 0;
    for (i32 i = base; i < base+8; ++i, ++j) {
        i32 k = stride * (i < width ? i : width-1);
        f32 r = x[k], s = x[k+1];
        a[j] = 2*r + 3*s;
        b[j] = 3*r - 2*s;
    }
    const volatile u8 *v = x;
    for (i32 i = 0; i < 8; ++i) {
        i32 k = stride * (i+base < width ? i+base : width-1);
        if (a[i] != 2*v[k] + 3*v[k+1] || b[i] != 3*v[k] - 2*v[k+1]) return 1;
    }
    return 0;
}

global i32 test_main() {
    f32 rows[32], ref_rows[32];
    u8 bytes[32];
    for (i32 i = 0; i < 32; ++i) bytes[i] = (u8)(i*13);
    for (i32 pitch = 6; pitch <= 10; ++pitch) {
        for (i32 i = 0; i < 32; ++i) rows[i] = ref_rows[i] = (f32)(i - 19);
        columns(rows, pitch);
        volatile f32 *v = ref_rows;
        for (i32 i = 0; i < 8; ++i) {
            f32 x = v[i], y = v[i+pitch], z = v[i+2*pitch];
            v[i] = x + y;
            v[i+pitch] = y - z;
            v[i+2*pitch] = z + x;
        }
        for (i32 i = 0; i < 32; ++i) if (rows[i] != ref_rows[i]) return 4;
        if (planes(bytes, 2, pitch, 3)) return 5;
    }
    i32 a[16];
    u32 b[16];
    for (i32 i = 0; i < 16; ++i) {
        a[i] = i - 8;
        b[i] = 0x80000000u32 + ((u32)i << 20);
    }
    scale(a, b, 0.5f32);
    for (i32 i = 0; i < 16; ++i) {
        if (a[i] != (i - 8)/2 || b[i] != 0x40000000u32 + ((u32)i << 19)) return 3;
    }
    if (doubles(3, 2, 1, 4) != 126) return 1;
    if (quotients(6, 2, 8, 4) != 49) return 2;
    return 0;
}
