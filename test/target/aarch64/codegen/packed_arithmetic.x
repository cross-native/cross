// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union float_word { f32 f; u32 u; };

static volatile u32 left_branch;
static volatile u32 right_branch;

[[noinline]] static f32 transform(in f32 *results, in f32 x, in f32 y, in f32 z, in u32 choice) {
    f32 scale, bias, factor;
    if (choice) {
        left_branch = 1u32;
        scale = x * 2.0f32;
        bias = y + 3.0f32;
        factor = z - 5.0f32;
    } else {
        right_branch = 3u32;
        scale = y + 5.0f32;
        bias = z - 2.0f32;
        factor = x * 4.0f32;
    }
    const f32 a = (x / 1.25f32 + x) / (x + 2.0f32);
    const f32 b = (y / 1.25f32 + y) / (y + 2.0f32);
    const f32 c = (z / 1.25f32 + z) / (z + 2.0f32);
    results[0] = a;
    results[1] = b;
    results[2] = c;
    return (scale + bias) * factor;
}

[[noinline]] static f32 ordered(in const f32 *x, in const f32 *y, in u32 n) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) sum = sum + x[i] * y[i];
    return sum;
}


[[noinline, link_name("cyclic")]] static f32 cyclic(in const f32 *a, in const f32 *b, in const f32 *c, in f32 *r) {
    const f32 ax = a[0] - c[0], ay = a[1] - c[1], az = a[2] - c[2];
    const f32 bx = b[0] - c[0], by = b[1] - c[1], bz = b[2] - c[2];
    const f32 x = ay * bz - az * by;
    const f32 y = az * bx - ax * bz;
    const f32 z = ax * by - ay * bx;
    const f32 length = (x * x + y * y) + z * z;
    r[0] = x;
    r[1] = y;
    r[2] = z;
    return length;
}

[[packed]] struct odd_floats { u8 guard; f32 x, y, z, w; u8 end; };

[[noinline]] static void four(in struct odd_floats *dest, in const struct odd_floats *a,
                             in const struct odd_floats *b) {
    const f32 x = a->x * b->x, y = a->y * b->y;
    const f32 z = a->z * b->z, w = a->w * b->w;
    dest->x = x + x;
    dest->y = y + y;
    dest->z = z + z;
    dest->w = w + w;
}

[[noinline]] static void two(in f64 *dest, in const f64 *a, in const f64 *b) {
    const f64 x = a[0] - b[0], y = a[1] - b[1];
    dest[0] = x * x;
    dest[1] = y * y;
}

[[noinline, link_name("pair_sum")]] static f64 pair_sum(in const f64 *a, in const f64 *b) {
    const f64 x = a[0] - b[0], y = a[1] - b[1];
    return x + y;
}

// Both input bases arrive in argument registers. The cost of a third
// lane includes its address until allocation proves writeback is legal.
[[noinline, link_name("dot_three")]] static f32 dot_three(in const f32 *a, in const f32 *b) {
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
}

typedef f32 f32x2 [[vector_size(8)]];
typedef f32 f32x4 [[vector_size(16)]];

[[noinline, link_name("forward_pair")]] static f32 forward_pair(in f32x2 v) {
    return v[0] + v[1];
}

[[noinline, link_name("reverse_pair")]] static f32 reverse_pair(in f32x2 v) {
    return v[1] + v[0];
}

[[noinline, link_name("seeded_pair")]] static f32 seeded_pair(in f32x2 v, in f32 z) {
    return z + v[0] + v[1];
}

[[noinline]] static f32x2 columns2(in const f32 *p) {
    f32x2 a = (f32x2)p[0];
    a[1] = p[2];
    f32x2 b = (f32x2)p[1];
    b[1] = p[3];
    return (a * (f32x2)5.0f32 + b * (f32x2)2.0f32);
}

[[noinline]] static f32x2 columns3(in const f32 *p) {
    f32x2 a = (f32x2)p[0];
    a[1] = p[3];
    f32x2 b = (f32x2)p[1];
    b[1] = p[4];
    f32x2 c = (f32x2)p[2];
    c[1] = p[5];
    return (a * (f32x2)5.0f32 + b * (f32x2)2.0f32 + c * (f32x2)3.0f32);
}

[[noinline]] static f32x2 columns4(in const f32 *p) {
    f32x2 a = (f32x2)p[0];
    a[1] = p[4];
    f32x2 b = (f32x2)p[1];
    b[1] = p[5];
    f32x2 c = (f32x2)p[2];
    c[1] = p[6];
    f32x2 d = (f32x2)p[3];
    d[1] = p[7];
    return (a * (f32x2)5.0f32 + b * (f32x2)2.0f32 + c * (f32x2)3.0f32 + d * (f32x2)4.0f32);
}

[[noinline]] static f32x2 separate_rows(in const f32 *p, in const f32 *q) {
    f32x2 a = (f32x2)p[0], b = (f32x2)p[1], c = (f32x2)p[2], d = (f32x2)p[3];
    a[1] = q[0];
    b[1] = q[1];
    c[1] = q[2];
    d[1] = q[3];
    return a + b * (f32x2)2.0f32 + c * (f32x2)3.0f32 + d * (f32x2)4.0f32;
}

[[noinline]] static f32x4 visible_high(in f32 x, in f32 y) {
    f32x4 v = (f32x4)x;
    v[1] = y;
    v[2] = y + y;
    return v;
}

[[noinline]] static f32 scaled_signed(in i32 x) { return (f32)x / 65536.0f32; }
[[noinline]] static f64 scaled_unsigned(in u64 x) { return (f64)x * 0.0625f64; }

[[noinline, link_name("points")]] global i32 points(in const f32 *p, in const f32 *coeff, in i32 *dest, in u32 n, in f32 k) {
    i32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        const f32 v = p[i];
        const f32 a = coeff[0] * v + coeff[3];
        const f32 b = coeff[1] * v + coeff[4];
        const f32 c = coeff[2] * v + coeff[5];
        f32 scale = k / c;
        const f32 tx = a * scale * 3.0f32 + 1.25f32;
        const f32 ty = b * scale * 3.0f32 + 2.5f32;
        i32 x = (i32)tx, y = (i32)ty;
        dest[i * 2] = x;
        dest[i * 2 + 1] = y;
        sum = sum + x - y;
    }
    return sum;
}
[[noinline, link_name("bins")]] global u32 bins(in const f32 *p, in const f32 *coeff, in u32 n, in f32 k) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        const f32 v = p[i];
        const f32 a = coeff[0] * v + coeff[3];
        const f32 b = coeff[1] * v + coeff[4];
        const f32 c = coeff[2] * v + coeff[5];
        f32 scale = k / c;
        const f32 tx = a * scale * 3.0f32 + 21.25f32;
        const f32 ty = b * scale * 3.0f32 + 33.25f32;
        u32 x = (u32)tx, y = (u32)ty;
        sum += x ^ y;
    }
    return sum;
}

[[noinline, link_name("outside")]] global u32 outside(in f32 x, in f32 bound, in u32 hit) {
    return x > bound || x < -bound ? hit : 0u32;
}

[[noinline, link_name("inside_closed")]] global u32 inside_closed(in f64 x, in f64 bound, in u32 hit) {
    return x >= -bound && x <= bound ? hit : 0u32;
}

[[noinline, link_name("asymmetric")]] global u32 asymmetric(in f32 x, in f32 bound, in u32 hit) {
    return x >= bound || x < -bound ? hit : 0u32;
}

global i32 test_main() {
    f32 results[3];
    union float_word w;
    w.u = 0x80000000u32;
    transform(results, w.f, w.f, w.f, 0u32);
    for (u32 i = 0; i < 3u32; ++i) {
        w.f = results[i];
        if (w.u != 0x80000000u32) return 1;
    }
    w.u = 0x7fc01234u32;
    transform(results, w.f, w.f, w.f, 1u32);
    for (u32 i = 0; i < 3u32; ++i) if (results[i] == results[i]) return 2;
    transform(results, w.f, -0.0f32, 0.0f32, 1u32);
    if (results[0] == results[0]) return 4;
    w.f = results[1];
    if (w.u != 0x80000000u32) return 5;
    w.f = results[2];
    if (w.u != 0u32) return 6;
    if (transform(results, 1.0f32, 2.0f32, 3.0f32, 0u32) != 32.0f32) return 7;
    if (transform(results, 1.0f32, 2.0f32, 3.0f32, 1u32) != -14.0f32) return 8;
    f32 x[37];
    f32 y[37];
    volatile f32 scalar = 0.0f32;
    for (u32 i = 0; i < 37u32; ++i) {
        x[i] = i % 4u32 == 0u32 ? 16777216.0f32 :
               i % 4u32 == 2u32 ? -16777216.0f32 : 1.0f32;
        y[i] = 1.0f32;
        scalar = scalar + x[i] * y[i];
        if (ordered(x, y, i + 1u32) != scalar) return 3;
    }
    f32 a[3] = {1.0f32, 2.0f32, 5.0f32};
    f32 b[3] = {-3.0f32, 3.0f32, 4.0f32};
    f32 origin[3] = {};
    f32 dest[4] = {0.0f32, 0.0f32, 0.0f32, 123.0f32};
    if (cyclic(a, b, origin, dest) != 491.0f32 || dest[0] != -7.0f32 || dest[1] != -19.0f32 ||
        dest[2] != 9.0f32 || dest[3] != 123.0f32) return 9;
    // Reusing the base as the destination must keep all old input lanes.
    if (cyclic(a, b, origin, a) != 491.0f32 || a[0] != -7.0f32 || a[2] != 9.0f32) return 10;
    // The low pair and last scalar may overwrite the common input.
    f32 window[5] = {71.0f32, 1.0f32, 2.0f32, 3.0f32, 79.0f32};
    f32 left_edge[3] = {4.0f32, 1.0f32, 5.0f32};
    f32 right_edge[3] = {0.0f32, 6.0f32, 4.0f32};
    if (cyclic(left_edge, right_edge, &window[1], &window[1]) != 227.0f32 ||
        window[1] != -9.0f32 || window[2] != -5.0f32 || window[3] != 11.0f32 ||
        window[0] != 71.0f32 || window[4] != 79.0f32) return 32;
    union float_word nan;
    nan.u = 0x7fc01234u32;
    struct odd_floats left = {1, nan.f, -0.0f32, 3.0f32, -2.0f32, 2};
    struct odd_floats right = {3, 1.0f32, 2.0f32, -2.0f32, 3.0f32, 4};
    struct odd_floats result = {5, 0, 0, 0, 0, 6};
    four(&result, &left, &right);
    w.f = result.x;
    if (w.u != nan.u) return 11;
    w.f = result.y;
    if (w.u != 0x80000000u32 || result.z != -12.0f32 || result.w != -12.0f32 ||
        result.guard != 5 || result.end != 6) return 12;
    f64 lhs[2] = {2.0f64, -4.0f64}, rhs[2] = {5.0f64, 6.0f64};
    two(lhs, lhs, rhs);
    if (lhs[0] != 9.0f64 || lhs[1] != 100.0f64) return 13;
    if (scaled_signed(-2147483647i32) != -32768.0f32 ||
        scaled_unsigned(0xffffffffffffffffu64) != 1152921504606846976.0f64) return 14;
    f32 data[8] = {1.0f32, 2.0f32, 3.0f32, 4.0f32, 5.0f32, 6.0f32, 7.0f32, 8.0f32};
    f32x2 r2 = columns2(data);
    f32x2 r3 = columns3(data);
    f32x2 r4 = columns4(data);
    if (r2[0] != 9.0f32 || r2[1] != 23.0f32 || r3[0] != 18.0f32 || r3[1] != 48.0f32 ||
        r4[0] != 34.0f32 || r4[1] != 90.0f32) return 15;
    f32x4 v = visible_high(-0.0f32, 4.0f32);
    w.f = v[3];
    if (w.u != 0x80000000u32 || v[1] != 4.0f32 || v[2] != 8.0f32) return 16;
    const f32x2 rows = separate_rows(data, data + 1);
    if (rows[0] != 30.0f32 || rows[1] != 40.0f32) return 17;
    const f32 input[4] = {-1.0f32, 0.0f32, 1.0f32, 2.0f32};
    const f32 coeff[6] = {2.0f32, -3.0f32, 0.0f32, -1.0f32, 2.0f32, 2.0f32};
    i32 output[8];
    if (points(input, coeff, output, 4, 2.0f32) != -10 ||
        output[0] != -7 || output[1] != 17 || output[2] != -1 || output[3] != 8 ||
        output[4] != 4 || output[5] != 0 || output[6] != 10 || output[7] != -9) return 18;
    if (bins(input, coeff, 4, 2.0f32) != 130 || bins(input, coeff, 1, 2.0f32) != 60 ||
        points(input, coeff, output, 0, 0.0f32) != 0) return 19;
    if (outside(-2.0f32, 2.0f32, 7) || outside(-3.0f32, 2.0f32, 7) != 7 ||
        outside(-0.0f32, -1.0f32, 7) != 7 || outside(-0.0f32, 0.0f32, 7) ||
        outside(nan.f, 1.0f32, 7) || outside(1.0f32, nan.f, 7)) return 20;
    if (inside_closed(-2.0f64, 2.0f64, 7) != 7 || inside_closed(3.0f64, 2.0f64, 7) ||
        inside_closed(-0.0f64, -0.0f64, 7) != 7 || inside_closed(0.0f64, -1.0f64, 7) ||
        inside_closed((f64)nan.f, 1.0f64, 7)) return 21;
    if (asymmetric(2.0f32, 2.0f32, 7) != 7 || asymmetric(-2.0f32, 2.0f32, 7)) return 22;
    f64 zeros[2] = {0.0f64, 0.0f64};
    union double_word { f64 f; u64 u; };
    union double_word first, second, bits;
    first.u = 0x7ff8000000000123u64;
    second.u = 0x7ff8000000000456u64;
    f64 pair[2] = {first.f, second.f};
    bits.f = pair_sum(pair, zeros);
    if (bits.u != first.u) return 23;
    pair[0] = -0.0f64;
    pair[1] = -0.0f64;
    bits.f = pair_sum(pair, zeros);
    if (bits.u != 0x8000000000000000u64) return 24;
    f32 cancel[3] = {100000000.0f32, -100000000.0f32, 1.0f32};
    f32 ones[3] = {1.0f32, 1.0f32, 1.0f32};
    if (dot_three(cancel, ones) != 1.0f32 || dot_three(ones, ones) != 3.0f32) return 25;
    union float_word other;
    other.u = 0x7fc05678u32;
    f32x2 operands = (f32x2)nan.f;
    operands[1] = other.f;
    w.f = forward_pair(operands);
    if (w.u != nan.u) return 26;
    w.f = reverse_pair(operands);
    if (w.u != other.u) return 27;
    operands[0] = -100000000.0f32;
    operands[1] = 1.0f32;
    if (seeded_pair(operands, 100000000.0f32) != 1.0f32) return 28;
    return 0;
}
