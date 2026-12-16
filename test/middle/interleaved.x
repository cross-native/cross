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

global i32 test_main() {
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
