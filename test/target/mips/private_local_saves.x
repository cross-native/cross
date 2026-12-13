// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 (*kernel)(u32 n, u32 lo, u32 hi);
global u32 canary_failures = 0;
global u32 separate_call(kernel function, u32 a, u32 b, u32 c);

global volatile f32 samples[12];
global volatile u32 words[16];

[[noinline]] static f32 dot(f32 scale) {
    f32 a = samples[0], b = samples[1], c = samples[2], d = samples[3];
    f32 e = samples[4], f = samples[5], g = samples[6], h = samples[7];
    f32 i = samples[8], j = samples[9], k = samples[10], l = samples[11];
    return (a*g + b*h + c*i + d*j + e*k + f*l) * scale;
}

// All the saved FP colors occur on one arm. With equal numbers
// of calls and entries, separate placement makes a local save cheaper.
[[noinline]] static f32 optional_sum(u32 gate) {
    if (gate == 0) return 0.0f32;
    f32 a = samples[0], b = samples[1], c = samples[2], d = samples[3];
    f32 e = samples[4], f = samples[5], g = samples[6], h = samples[7];
    f32 i = samples[8], j = samples[9], k = samples[10], l = samples[11];
    return a*g + b*h + c*i + d*j + e*k + f*l;
}

[[noinline]] global u32 conditional(u32 gate, u32 lo, u32 hi) {
    return (u32)optional_sum(gate) + 1;
}

[[noinline]] static u32 fold(u32 offset) {
    u32 a = words[0], b = words[1], c = words[2], d = words[3];
    u32 e = words[4], f = words[5], g = words[6], h = words[7];
    u32 i = words[8], j = words[9], k = words[10], l = words[11];
    u32 m = words[12], n = words[13], o = words[14], p = words[15];
    return (a*i + b*j + c*k + d*l + e*m + f*n + g*o + h*p) ^ offset;
}

[[noinline]] global u32 first(u32 n, u32 lo, u32 hi) {
    if (n < 10) return fold(n) + (u32)dot((f32)n);
    return n;
}

[[noinline]] global u32 second(u32 n, u32 lo, u32 hi) {
    return fold(n + 1) + (u32)dot((f32)(n + 1));
}

[[noinline]] static u32 recur(u32 depth) {
    if (depth == 0) return fold(depth);
    return recur(depth - 1) + depth;
}

[[noinline]] static f32 scatter(f32 a, f32 b, u32 flag, const f32 *q, f32 *dest) {
    f32 scale = 1.0f32;
    if (flag) scale = *q;
    f32 u = a * scale;
    f32 v = b * scale;
    dest[0] = a;
    dest[1] = b;
    return u + v;
}
[[noinline]] global f32 apply_scale(u32 f, f32 *q, f32 *dest) {
    return scatter(q[1], q[2], f, q, dest) + q[3];
}

global i32 test_entry() {
    for (u32 i = 0; i < 12; ++i) samples[i] = (f32)(i + 1);
    for (u32 i = 0; i < 16; ++i) words[i] = i + 1;
    if (separate_call(first, 3, 0, 0) != (492 ^ 3) + 217 * 3) return 1;
    if (separate_call(second, 4, 0, 0) != (492 ^ 5) + 217 * 5) return 2;
    if (separate_call(conditional, 0, 0, 0) != 1) return 5;
    if (separate_call(conditional, 1, 0, 0) != 218) return 6;
    f32 factors[4] = { 3.0f32, 5.0f32, 7.0f32, 2.0f32 };
    f32 dst[2];
    if (apply_scale(0, factors, dst) != 14.0f32 || apply_scale(1, factors, dst) != 38.0f32) return 3;
    if (dst[0] != 5.0f32 || dst[1] != 7.0f32) return 4;
    return canary_failures || first(20, 0, 0) != 20 || recur(4) != 502;
}
