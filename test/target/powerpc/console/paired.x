// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
typedef f32 pair [[vector_size(8), aligned(4)]];
typedef f32 quad [[vector_size(16), aligned(4)]];
union bits { u32 word[4]; quad value; };

[[noinline]] global pair duplicate(in const f32 *p) { return (pair)*p; }

[[noinline]] global quad scale(quad x, f32 c, quad y) {
    return x * (quad)c + y;
}

[[noinline]] global quad overflow(quad a, quad b, quad c, quad d, quad e, quad f, pair g, quad h) {
    return a + b + c + d + e + f + (quad)g[1] + h;
}

[[noinline]] global pair operate(pair a, pair b, pair c, u32 op) {
    switch (op) {
    case 0: return a + b;
    case 1: return a - b;
    case 2: return a * b;
    case 3: return a / b;
    case 4: return -a;
    case 5: return a * b + c;
    case 6: return a * b - c;
    case 7: return -(a * b + c);
    case 8: return c - a * b;
    case 9: return a * (pair)b[0];
    case 10: return a * (pair)b[1];
    default: return a * (pair)c[1] + b;
    }
}

[[noinline]] global void transfer(in const pair *a, in pair *b, u32 i) {
    b[0] = a[0];
    b[1] = a[1];
    b[i] = a[0] + a[i];
    b[3] = -a[0];
    b[4] = a[0] + a[0];
}

[[noinline]] global quad across_call(quad x, quad y, u32 n) {
    quad z = scale(x, 2.0f32, y);
    for (u32 i = 0; i < n; ++i) {
        z = scale(z, 0.5f32, y);
        z[i] = x[3u32 - i];
    }
    return z;
}

global i32 pairs() {
    f32 inputs[] = {6.0f32, 12.0f32, 2.0f32, 4.0f32};
    pair a = *(pair *)inputs, b = *(pair *)(inputs + 2);
    pair splat = duplicate(inputs + 1);
    if (splat[0] != 12 || splat[1] != 12) return 9;
    f32 expect[] = {8,16, 4,8, 12,48, 3,3, -6,-12, 13,49, 11,47, -13,-49, -11,-47, 12,24, 24,48, 8,16};
    for (u32 op = 0; op < 12; ++op) {
        pair r = operate(a, b, (pair)1.0f32, op);
        if (r[0] != expect[2*op] || r[1] != expect[2*op+1]) return 10 + (i32)op;
    }
    quad z = across_call(*(quad *)inputs, (quad)2.0f32, 2u32);
    if (z[0] != 4 || z[1] != 2 || z[2] != 4.5f32 || z[3] != 5.5f32) return 22;
    quad s = overflow(z, z, z, z, z, z, a, z);
    if (s[0] != 40 || s[1] != 26 || s[2] != 43.5f32 || s[3] != 50.5f32) return 26;
    union bits src[2], dst[3];
    src[0].word[0] = 1;
    src[0].word[1] = 0x807fffffu32;
    src[0].word[2] = 0x7fc01234u32;
    src[0].word[3] = 0xffc02345u32;
    src[1].value = (quad)1.0f32;
    transfer((pair *)src, (pair *)dst, 2u32);
    for (u32 j = 0; j < 4; ++j) if (src[0].word[j] != dst[0].word[j]) return 23;
    if (dst[1].value[0] != 1 || dst[1].value[1] != 1) return 25;
    if (dst[1].word[2] != 0x80000001u32 || dst[1].word[3] != 0x007fffffu32) return 24;
    return 0;
}
