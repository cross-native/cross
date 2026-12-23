// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bodies that hold about ten floating values while they convert, compare with
// zero, and call: on MIPS their values share the registers that these
// operations use as scratches. All values are small integers, so every
// result is exact.
struct Matrix { f32 rows[3][3]; };

[[noinline]] global f32 half(in f32 x) { return x * 0.5f32; }

// Ten values live at once and nothing else.
[[noinline]] global void multiply(in struct Matrix *product, in const struct Matrix *left, in f32 (*right)[3]) {
    const f32 a = left->rows[0][0], b = left->rows[0][1], c = left->rows[0][2];
    const f32 d = left->rows[1][0], e = left->rows[1][1], f = left->rows[1][2];
    const f32 g = left->rows[2][0], h = left->rows[2][1], i = left->rows[2][2];
    for (u32 column = 0; column < 3; column++) {
        const f32 x = right[0][column], y = right[1][column], z = right[2][column];
        product->rows[0][column] = a * x + b * y + c * z;
        product->rows[1][column] = d * x + e * y + f * z;
        product->rows[2][column] = g * x + h * y + i * z;
    }
}

// Conversions in both directions while the inputs stay live.
[[noinline]] global i32 convert(in const f32 *v, in const u32 *n, out f32 rest) {
    const f32 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6], h = v[7];
    const i32 first = (i32)(a * b) + (i32)(c - d);
    const u32 second = (u32)(e + f);
    const f32 third = (f32)n[0] + (f32)n[1];
    const u8 fourth = (u8)(g * h);
    rest = a + b + c + d + e + f + g + h + third;
    return first + (i32)second * 3 + fourth;
}

// Comparisons with zero in a loop and at its exit.
[[noinline]] global f32 signs(in const f32 *v, in u32 count, in f32 scale) {
    f32 below = 0.0f32, above = 0.0f32, zeros = 0.0f32, sum = 0.0f32, product = 1.0f32, last = 0.0f32;
    for (u32 i = 0; i < count; i++) {
        const f32 x = v[i];
        if (x == 0.0f32) zeros += scale;
        else if (x < 0.0f32) below += x;
        else above += x * scale;
        sum += x;
        if (last != 0.0f32) product *= 2.0f32;
        last = x;
    }
    return below + above * 2.0f32 + zeros * 3.0f32 + sum * 5.0f32 + product * 7.0f32 + last;
}

// Values that cross a call, and values between two of them.
[[noinline]] global f32 around(in const f32 *v) {
    const f32 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6], h = v[7];
    const f32 middle = half(a + b);
    const f32 p = a * c, q = b * d, r = c * e, s = d * f, t = e * g, u = f * h;
    const f32 inner = (p + q) * (r + s) + (t + u) * (p - q) + (r - s) * (t - u);
    return half(inner) + middle + (f32)(i32)(g + h) + a;
}

// Doubles take register pairs.
[[noinline]] global f64 pairs(in const f64 *v, in u32 n) {
    const f64 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6], h = v[7];
    const f64 wide = (f64)n;
    const i32 whole = (i32)(a * b);
    f64 total = a * c + b * d + e * g + f * h + wide;
    if (h == 0.0f64) total += 1.0f64;
    return total + (f64)whole + (a - b) * (c - d) + (e - f) * (g - h);
}

global i32 test_entry() {
    const struct Matrix left = { { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 } } };
    f32 right[3][3] = { { 1, 0, 2 }, { 0, 1, 1 }, { 3, 1, 0 } };
    struct Matrix product;
    multiply(&product, &left, right);
    const f32 expected[3][3] = { { 10, 5, 4 }, { 22, 11, 13 }, { 34, 17, 22 } };
    for (u32 i = 0; i < 9; i++)
        if (product.rows[i / 3][i % 3] != expected[i / 3][i % 3]) return 1;
    const f32 v[8] = { 3, 5, 9, 2, 6, 4, 7, 8 };
    const u32 n[2] = { 100, 4000000000 };
    f32 rest;
    if (convert(v, n, rest) != 15 + 7 + 30 + 56) return 2;
    if (rest != 44.0f32 + 4000000100.0f32) return 3;
    const f32 mixed[6] = { 2, 0, -3, 4, 0, -1 };
    if (signs(mixed, 6, 2.0f32) != -4.0f32 + 24.0f32 + 12.0f32 + 10.0f32 + 56.0f32 - 1.0f32) return 4;
    if (around(v) != ((27.0f32 + 10.0f32) * (54.0f32 + 8.0f32) + (42.0f32 + 32.0f32) * (27.0f32 - 10.0f32) +
                      (54.0f32 - 8.0f32) * (42.0f32 - 32.0f32)) * 0.5f32 + 4.0f32 + 15.0f32 + 3.0f32) return 5;
    const f64 w[8] = { 3, 5, 9, 2, 6, 4, 7, 0 };
    if (pairs(w, 4000000000) != 27.0f64 + 10.0f64 + 42.0f64 + 0.0f64 + 4000000000.0f64 + 1.0f64 + 15.0f64 -
        14.0f64 + 14.0f64) return 6;
    return 0;
}
global i32 test_main() { return test_entry(); }
