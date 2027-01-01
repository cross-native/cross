// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union representation { f32 number; u32 bits; };

static u32 bits(in f32 x) {
    union representation v;
    v.number = x;
    return v.bits;
}

[[noinline]] global i32 records(in i32 seed) {
    f32 input[44], pairs[11], quads[11];
    for (i32 i = 0; i < 11; ++i) {
        input[4*i] = 16777216.0f32;
        input[4*i+1] = (f32)(seed+i);
        input[4*i+2] = -16777216.0f32;
        input[4*i+3] = (f32)(seed-i);
    }
    for (i32 i = 0; i < 11; ++i) {
        i32 k = i*2;
        pairs[i] = (input[k] + input[k+1] + input[k+22] + input[k+23]) * 0.375f32;
    }
    for (i32 i = 0; i < 11; ++i) {
        i32 k = i*4;
        quads[i] = (input[k] + input[k+1] + input[k+2] - input[k+3]) * 0.125f32;
    }
    const volatile f32 *v = input;
    for (i32 i = 0; i < 11; ++i) {
        i32 k = i*2;
        if (bits(pairs[i]) != bits((v[k]+v[k+1]+v[k+22]+v[k+23])*0.375f32)) return 1;
        k = i*4;
        if (bits(quads[i]) != bits((v[k]+v[k+1]+v[k+2]-v[k+3])*0.125f32)) return 2;
    }
    return 0;
}

[[noinline]] global i32 channels(in const u8 *src, in i32 start, in i32 last, in i32 scale) {
    f32 a[12], b[12];
    i32 pos = 0;
    for (i32 i = start; i < start+12; ++i, ++pos) {
        i32 k = (i < last ? i : last)*scale;
        f32 x = src[k], y = src[k+1];
        a[pos] = 0.32893f32*x + 0.78943f32*y - 64.0f32;
        b[pos] = 0.68923f32*y - 0.92789f32*x;
    }
    if (pos != 12) return 3;
    const volatile u8 *v = src;
    for (i32 i = 11; i >= 0; --i) {
        i32 k = (i+start < last ? i+start : last)*scale;
        f32 x = v[k], y = v[k+1];
        if (bits(a[i]) != bits(0.32893f32*x + 0.78943f32*y - 64.0f32)) return 4;
        if (bits(b[i]) != bits(0.68923f32*y - 0.92789f32*x)) return 5;
    }
    return 0;
}

[[noinline]] global void overlap(in f32 *dst, in f32 *src) {
    for (i32 i = 0; i < 9; ++i)
        dst[i] = src[2*i] + src[2*i+1];
}

[[noinline]] global u8 *bytes_of(in f32 *p) {
    return (u8 *)p;
}

// The input is the result of the very call that captures the output.
// Each step must read the preceding step's store.
[[noinline]] global i32 captured() {
    f32 x[13], y[13];
    for (i32 i = 0; i < 13; ++i) { x[i] = (f32)(i+1); y[i] = (f32)(i+1); }
    const u8 *src = bytes_of(x);
    for (i32 i = 0; i < 12; ++i) {
        f32 a = src[i*4+1], b = src[i*4+2];
        x[i+1] = 0.125f32*a + 0.25f32*b + 1.75f32;
    }
    const volatile u8 *v = bytes_of(y);
    for (i32 i = 0; i < 12; ++i) {
        f32 a = v[i*4+1], b = v[i*4+2];
        y[i+1] = 0.125f32*a + 0.25f32*b + 1.75f32;
        if (bits(x[i+1]) != bits(y[i+1])) return 9;
    }
    return 0;
}

#define RECORDS 12
// Saturate and pack a record of mixed differences. The destination
// stride may make later iterations overwrite part of an earlier row.
static u8 channel(in i32 x) {
    i32 outside = 0 - (i32)(x >= 0);
    return (u8)((u32)x > 255u32 ? outside : x);
}

[[noinline, runtime_only]] global void differences(in const volatile i32 *src, in u8 *dst, in i32 step) {
    i32 local[96];
    for (i32 j = 0; j < 96; ++j) local[j] = src[j];
    i32 *p = local;
    u8 *d = dst;
    for (i32 i = 0; i < RECORDS; ++i, p += 8, d += step) {
        i32 a = p[1] * 13 + p[3];
        i32 c = p[4], e = p[5], f = p[6];
        i32 b = c - p[7];
        d[2] = channel((a + b) >> 5);
        d[5] = channel((a - b) >> 5);
        d[0] = channel(p[0]);
        d[7] = channel(p[2]);
        d[4] = channel((e + a) >> 3);
        d[3] = channel((f - b) >> 3);
        d[6] = channel((e + f) >> 2);
        d[1] = channel(c);
    }
}

// The same with a clamp of nested tests, as stb_image writes it.
static u8 nested(in i32 x) {
    if ((u32)x > 255u32) {
        if (x < 0) return 0;
        if (x > 255) return 255;
    }
    return (u8)x;
}

[[noinline, runtime_only]] global void clamped(in const volatile i32 *src, in u8 *dst, in i32 step) {
    i32 local[96];
    for (i32 j = 0; j < 96; ++j) local[j] = src[j];
    i32 *p = local;
    u8 *d = dst;
    for (i32 i = 0; i < RECORDS; ++i, p += 8, d += step) {
        i32 a = p[1] * 13 + p[3];
        i32 c = p[4], e = p[5], f = p[6];
        i32 b = c - p[7];
        d[2] = nested((a + b) >> 5);
        d[5] = nested((a - b) >> 5);
        d[0] = nested(p[0]);
        d[7] = nested(p[2]);
        d[4] = nested((e + a) >> 3);
        d[3] = nested((f - b) >> 3);
        d[6] = nested((e + f) >> 2);
        d[1] = nested(c);
    }
}

static u8 bounded(in i32 x) {
    if (x < 0) return 0;
    if (x > 255) return 255;
    return (u8)x;
}

static i32 verify_rows() {
    i32 steps[8] = {0, 1, -5, 7, 8, 9, 19, -20};
    i32 edges[8] = {-1, 0, 1, 254, 255, 256, (i32)0x80000000u32, 0x7fffffff};
    u32 seed = 7654321u32;
    i32 x[96];
    u8 actual[512], expected[512];
    for (i32 k = 0; k < 32; ++k) {
        for (i32 j = 0; j < 96; ++j) {
            seed = seed * 1664525u32 + 1013904223u32;
            x[j] = (i32)seed >> 17;
        }
        for (i32 j = 0; j < RECORDS; ++j) x[j*8] = edges[(j+k)%8];
        for (i32 j = 0; j < 512; ++j) actual[j] = expected[j] = 77u8;
        i32 stride = steps[k%8];
        if (k & 8) clamped(x, actual+247, stride);
        else differences(x, actual+247, stride);
        for (i32 j = 0; j < RECORDS; ++j) {
            const volatile i32 *p = x+j*8;
            u8 *d = expected+247+j*stride;
            i32 a = 13*p[1]+p[3], b = p[4]-p[7];
            d[0] = bounded(p[0]);
            d[1] = bounded(p[4]);
            d[2] = bounded((a+b) >> 5);
            d[3] = bounded((p[6]-b) >> 3);
            d[4] = bounded((p[5]+a) >> 3);
            d[5] = bounded((a-b) >> 5);
            d[6] = bounded((p[5]+p[6]) >> 2);
            d[7] = bounded(p[2]);
        }
        for (i32 j = 0; j < 512; ++j) if (actual[j] != expected[j]) return 10;
    }
    return 0;
}

// The last store wins when two iterations use the same index.
static const u8 order[16] = {7, 1, 1, 2, 0, 3, 4, 6, 3, 5, 7, 6, 2, 0, 5, 4};

[[noinline]] global i32 scatter(const f32 *x, const f32 *w, i32 pitch) {
    i32 results[8];
    i32 j = 0;
    for (i32 y = 0; y < 2; ++y) {
        for (i32 i = 0; i < 8; ++i, ++j) {
            f32 a = x[y*pitch+i] * w[j];
            results[order[j]] = (i32)(a < 0 ? a - 0.5f32 : a + 0.5f32);
        }
    }
    if (j != 16) return 1;
    const volatile f32 *v = x;
    i32 reference[8];
    for (i32 k = 0; k < 16; ++k) {
        f32 a = v[(k/8)*pitch+k%8] * w[k];
        reference[order[k]] = (i32)(a < 0 ? a - 0.5f32 : a + 0.5f32);
    }
    for (i32 i = 0; i < 8; ++i) if (results[i] != reference[i]) return 2;
    return 0;
}


global i32 test_main() {
    union representation special;
    f32 input[16], weights[16];
    for (i32 k = 0; k < 16; ++k) {
        input[k] = (f32)(k - 9);
        weights[k] = 0.5f32;
    }
    if (scatter(input, weights, 8)) return 11;
    special.bits = 0x7fc00001u32;
    input[8] = special.number;
    input[9] = -0.0f32;
    input[10] = 1.0e20f32;
    input[11] = -1.0e20f32;
    if (scatter(input, weights, 8)) return 12;
    if (verify_rows() != 0) return 10;
    u8 bytes[64];
    for (i32 i = 0; i < 64; ++i) bytes[i] = (u8)(255-i*73);
    for (i32 i = 0; i < 16; ++i) {
        if (records(i) != 0) return 6;
        if (channels(bytes, 2, i, 4) != 0) return 7;
    }
    f32 x[18], y[18];
    for (i32 i = 0; i < 18; ++i) { x[i] = (f32)(i+1); y[i] = (f32)(i+1); }
    overlap(x+4, x);
    for (i32 i = 0; i < 9; ++i) y[i+4] = y[i*2]+y[i*2+1];
    for (i32 i = 0; i < 18; ++i) if (bits(x[i]) != bits(y[i])) return 8;
    return captured();
}

global i32 test_entry() { return test_main(); }
