// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls between Cross and C under aapcs64 with floating values, with
// floating_interop.c compiled by Clang: arguments in v0-v7 and on the
// stack among integer ones, results, homogeneous aggregates in SIMD and
// floating-point registers, other records in general registers and by
// reference, signaling NaNs that cross unchanged, and d8-d15 that both
// sides preserve. test_main returns 0, or the number of the failed check.

struct vec3 {
    f32 x;
    f32 y;
    f32 z;
};

struct quad {
    f64 v[4];
};

struct mixed {
    f64 a;
    f32 b;
};

struct five {
    f64 v[5];
};

union bits64 { f64 value; u64 bits; };

volatile f64 v_cell = 0.0;

static f64 h64(in f64 x) { v_cell = x; return v_cell; }

[[abi("aapcs64")]] typedef f64 (*binary)(in f64 x, in f64 y);

[[abi("aapcs64")]] {
    global f64 c_mix(in f64 a, in f32 b, in i32 c, in f64 d, in i64 e, in f32 f);
    global f64 c_many(in f64 a1, in f64 a2, in f64 a3, in f64 a4, in f64 a5, in f64 a6,
                      in f64 a7, in f64 a8, in f64 a9, in f32 a10, in f64 a11);
    global struct vec3 c_cross(in struct vec3 u, in struct vec3 v);
    global struct quad c_reverse(in struct quad q);
    global struct mixed c_mixed(in struct mixed m);
    global f64 c_five(in struct five f);
    global f64 c_apply(in binary f, in f64 x, in f64 y);
    global u64 c_bits(in f64 x);
    global f64 c_signaling();
    global i32 c_checks();

    global f64 cross_mix(in f64 a, in f32 b, in i32 c, in f64 d, in i64 e, in f32 f) {
        return a + b * 2.0f32 + (f64)c * 3.0 + d * 4.0 + (f64)e * 5.0 + f * 6.0f32;
    }

    global f64 cross_many(in f64 a1, in f64 a2, in f64 a3, in f64 a4, in f64 a5, in f64 a6,
                          in f64 a7, in f64 a8, in f64 a9, in f32 a10, in f64 a11) {
        return a1 + a2 * 2.0 + a3 * 3.0 + a4 * 4.0 + a5 * 5.0 + a6 * 6.0 + a7 * 7.0 +
               a8 * 8.0 + a9 * 9.0 + a10 * 10.0f32 + a11 * 11.0;
    }

    global struct vec3 cross_scale(in struct vec3 v, in f32 factor) {
        struct vec3 r;
        r.x = v.x * factor;
        r.y = v.y * factor;
        r.z = v.z * factor;
        return r;
    }

    global f64 cross_quad(in struct quad q, in struct mixed m, in struct five f) {
        return q.v[0] + q.v[1] * 2.0 + q.v[2] * 3.0 + q.v[3] * 4.0 + m.a + m.b + f.v[0] +
               f.v[1] * 2.0 + f.v[2] * 3.0 + f.v[3] * 4.0 + f.v[4] * 5.0;
    }

    // Thirty live values, more than the registers that calls change, so
    // that d8-d15 hold some: 1.0.
    global f32 cross_pressure(in f32 seed) {
        const f32 v0 = seed * 1.0f32;
        const f32 v1 = seed * 2.0f32;
        const f32 v2 = seed * 3.0f32;
        const f32 v3 = seed * 4.0f32;
        const f32 v4 = seed * 5.0f32;
        const f32 v5 = seed * 6.0f32;
        const f32 v6 = seed * 7.0f32;
        const f32 v7 = seed * 8.0f32;
        const f32 v8 = seed * 9.0f32;
        const f32 v9 = seed * 10.0f32;
        const f32 v10 = seed * 11.0f32;
        const f32 v11 = seed * 12.0f32;
        const f32 v12 = seed * 13.0f32;
        const f32 v13 = seed * 14.0f32;
        const f32 v14 = seed * 15.0f32;
        const f32 v15 = seed * 16.0f32;
        const f32 v16 = seed * 17.0f32;
        const f32 v17 = seed * 18.0f32;
        const f32 v18 = seed * 19.0f32;
        const f32 v19 = seed * 20.0f32;
        const f32 v20 = seed * 21.0f32;
        const f32 v21 = seed * 22.0f32;
        const f32 v22 = seed * 23.0f32;
        const f32 v23 = seed * 24.0f32;
        const f32 v24 = seed * 25.0f32;
        const f32 v25 = seed * 26.0f32;
        const f32 v26 = seed * 27.0f32;
        const f32 v27 = seed * 28.0f32;
        const f32 v28 = seed * 29.0f32;
        const f32 v29 = seed * 30.0f32;
        const f32 total = v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12
                          + v13 + v14 + v15 + v16 + v17 + v18 + v19 + v20 + v21 + v22 + v23
                          + v24 + v25 + v26 + v27 + v28 + v29;
        return total / (seed * 465.0f32);
    }

    global u64 cross_bits(in f64 x) {
        union bits64 cell;
        cell.value = x;
        return cell.bits;
    }

    global f64 cross_difference(in f64 x, in f64 y) { return x - y * 0.5; }
}

global u32 test_main() {
    const f64 one = h64(1.0);
    if (c_mix(one, 2.0f32, 3, 4.0, 5, 6.0f32) != 91.0) return 1u32;
    if (c_many(one, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0f32, 11.0) != 506.0) return 2u32;
    struct vec3 u;
    u.x = (f32)one;
    u.y = 2.0f32;
    u.z = 3.0f32;
    struct vec3 v;
    v.x = 4.0f32;
    v.y = 5.0f32;
    v.z = 6.0f32;
    const struct vec3 w = c_cross(u, v);
    if (w.x != -3.0f32 || w.y != 6.0f32 || w.z != -3.0f32) return 3u32;
    struct quad q;
    for (u32 i = 0u32; i < 4u32; ++i) q.v[i] = one + (f64)i;
    const struct quad r = c_reverse(q);
    if (r.v[0] != 4.0 || r.v[1] != 3.0 || r.v[2] != 2.0 || r.v[3] != 1.0) return 4u32;
    struct mixed m;
    m.a = one * 1.5;
    m.b = 0.25f32;
    const struct mixed n = c_mixed(m);
    if (n.a != 3.0 || n.b != 1.25f32) return 5u32;
    struct five f;
    for (u32 i = 0u32; i < 5u32; ++i) f.v[i] = one;
    if (c_five(f) != 15.0) return 6u32;
    // cross_difference(3, 2) + cross_difference(2, 3).
    if (c_apply(cross_difference, 3.0 * one, 2.0) != 2.0 + 0.5) return 7u32;
    // A signaling NaN keeps its bits through registers both ways.
    union bits64 cell;
    cell.bits = 0x7ff0000000000456u64;
    if (c_bits(cell.value) != 0x7ff0000000000456u64) return 8u32;
    cell.value = c_signaling();
    if (cell.bits != 0x7ff0000000000123u64) return 9u32;
    return (u32)c_checks() * 10u32;
}
