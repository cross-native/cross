// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 floats [[vector_size(32)]];
typedef u32 words [[vector_size(64)]];
typedef i32 ints [[vector_size(64)]];
typedef u8 bytes [[vector_size(16)]];
typedef i64 longs [[vector_size(32)]];
typedef i32 five [[ext_vector_type(5)]];
typedef f32 three [[ext_vector_type(3)]];

typedef u8 byte1 [[ext_vector_type(1)]];
typedef f64 double1 [[ext_vector_type(1)]];
typedef i32 int1 [[ext_vector_type(1)]];

[[noinline]] global byte1 byte_op(in byte1 a, in byte1 b) { return a + b; }
[[noinline]] global double1 double_op(in double1 a, in double1 b) { return a / b; }
[[abi("aapcs64"), noinline]] global int1 convert_one(in double1 a) { return a; }

// Keep all three sources live past a multi-register blend.
[[noinline]] global words blend_words(in words m, in words a, in words b, in words *keep) {
    words result = b ^ ((a ^ b) & m);
    *keep = (a + b) ^ m;
    return result;
}
[[noinline]] global int1 one_mask(in double1 a, in double1 b) {
    return a <= b;
}
[[noinline]] global int1 one_phi(in int1 v, in int1 scale, in u32 n) {
    for (u32 i = 0; i < n; ++i) v = v * scale;
    return v;
}

typedef u16 halves [[vector_size(32)]];
typedef f64 doubles [[vector_size(64)]];
typedef u32 batch [[vector_size(128)]];
typedef u32 packed_five [[ext_vector_type(5), aligned(1)]];
struct guarded { u8 first; packed_five v; u8 last; };
global struct guarded edge;
global volatile words saved;

[[noinline]] global halves pack(in floats f, in const words *w) {
    words v = *w;
    halves r = v;
    r[8] = (u16)f[5];
    return r;
}
[[noinline]] global doubles widen(in floats a) { return a; }
[[noinline]] global floats shrink(in doubles a) { return a; }
[[noinline]] global batch increment(in batch a) { return a + 3u32; }
[[noinline]] global void write_guarded(in volatile packed_five *p, in five v) { *p = v; }
[[noinline]] global five read_guarded(in const volatile packed_five *p) { return *p; }
[[noinline]] global ints wide_compare(in bytes a, in bytes b) { return ((ints)a + (ints)b) < 256; }
[[noinline]] global words cross_call(in words a, in words b, in words c) {
    return (a ^ b) + c;
}
[[noinline]] global ints promoted(in bytes a, in bytes b) { return (ints)a + (ints)b; }
[[noinline]] global longs quotient(in longs a, in longs b) { return a / b + a % b; }
[[noinline]] global words rotate_values(in words a, in words b, in u32 n) {
    for (u32 i = 0; i < n; ++i) {
        words tmp = a;
        a = b;
        b = tmp + 1u32;
    }
    return a;
}
[[noinline]] global five edit_lane(in five a, in u32 i) {
    five b = a + 31;
    b[i] = b[0] + a[i];
    return b;
}
[[noinline]] global three fractions(in three a, in three b) { return a / b; }
[[noinline]] global void add_loop(in floats *dst, in const floats *a, in const floats *b, in uptr n) {
    for (uptr i = 0; i < n; ++i) dst[i] = a[i] + b[i];
}
[[abi("aapcs64")]] {
    global floats c_shift(in floats x);
    global i32 c_check();
    [[noinline]] global floats transform(in floats x) { return x * 2.0f32 + 1.0f32; }
    global i32 test_main() {
        bytes a = 247, b = 29;
        a[15] = 7;
        ints sum = promoted(a, b);
        words x = 270, y = 39;
        for (u32 i = 0; i < 16; ++i) x[i] = (u32)sum[i] + i;
        saved = cross_call(x, y, x);
        words result = rotate_values(saved, y, 4);
        for (u32 i = 0; i < 16; ++i) {
            if (sum[i] != (i32)a[i] + b[i]) return 1;
            if (result[i] != (x[i] ^ 39u32) + x[i] + 2u32) return 2;
        }
        longs dividend = -53, divisor = 7;
        dividend[3] = 1234567890123i64;
        longs q = quotient(dividend, divisor);
        if (q[0] != -11 || q[3] != dividend[3] / 7 + dividend[3] % 7) return 3;
        five v = 8;
        v[4] = 13;
        five e = edit_lane(v, 4);
        if (e[4] != 52 || e[3] != 39) return 4;
        three t = 1.5f32, u = 0.5f32;
        three f = fractions(t, u);
        if (f[0] != 3.0f32 || f[2] != 3.0f32) return 5;
        floats left[3], right[3], outbuf[3];
        for (u32 i = 0; i < 3; ++i) {
            left[i] = (f32)i;
            right[i] = (f32)(4 - i);
        }
        right[2][6] = 9.0f32;
        add_loop(outbuf, left, right, 3);
        add_loop(outbuf, left, right, 0);
        floats r = c_shift(outbuf[2]);
        if (r[6] != 18.0f32 || r[7] != 12.0f32 || outbuf[1][0] != 4.0f32) return 6;
        // The following iteration reads the previous iteration's store.
        add_loop(&left[1], left, right, 2);
        if (left[1][3] != 4.0f32 || left[2][3] != 7.0f32) return 14;
        halves packed = pack(outbuf[2], &x);
        if (packed[8] != 4 || packed[15] != x[15]) return 8;
        doubles wide = widen(outbuf[2]);
        floats narrow = shrink(wide);
        if (wide[6] != 11.0f64 || narrow[6] != 11.0f32) return 9;
        batch large = 712;
        large[31] = 1259;
        batch next = increment(large);
        if (next[30] != 715 || next[31] != 1262) return 10;
        edge.first = 42;
        edge.last = 91;
        write_guarded(&edge.v, e);
        five seen = read_guarded(&edge.v);
        if (seen[4] != 52 || edge.first != 42 || edge.last != 91) return 11;
        ints masks = wide_compare(a, b);
        if (masks[0] != 0 || masks[15] != -1) return 12;
        byte1 byte_result = byte_op((byte1)235, (byte1)46);
        double1 double_result = double_op((double1)-17.0f64, (double1)2.0f64);
        int1 integral = convert_one(double_result);
        if (byte_result[0] != 25 || double_result[0] != -8.5f64 || integral[0] != -8) return 13;
        int1 mask = one_mask(double_result, (double1)0.0f64);
        int1 power = one_phi(integral, (int1)-3, 3);
        if (mask[0] != -1 || power[0] != 216) return 15;
        words keep;
        words blended = blend_words(result, x, y, &keep);
        for (u32 i = 0; i < 16; ++i) {
            if (blended[i] != ((x[i] & result[i]) | (y[i] & ~result[i]))) return 16;
            if (keep[i] != ((x[i] + y[i]) ^ result[i])) return 17;
        }
        return c_check();
    }
}
