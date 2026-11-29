// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Floating compares with constants and loaded values, transfers between
// general and floating registers, conversions, multiplies and divisions,
// and stores through pointers that may overlap, mixed with integer work
// that scheduling after register allocation may move between them and
// their readers. The values avoid NaNs and denormals, so that they hold
// under a profile that traps or flushes them; conversions to integers,
// which need MIPS II, are left out on MIPS I. The expected values were
// computed independently; test_entry returns zero when all match.

union word32 { f32 value; u32 bits; };

static const f32 samples[16] = {
    1.5f32, -2.25f32, 0.0f32, 7.0f32, -0.5f32, 3.75f32, 12.5f32, -9.0f32,
    0.125f32, 6.5f32, -1.0f32, 2.0f32, 15.25f32, -3.5f32, 4.0f32, 0.75f32};
static const f64 wides[12] = {
    0.5f64, -1.25f64, 3.0f64, 10.5f64, -7.75f64, 2.5f64, 6.0f64, -0.125f64,
    9.25f64, 1.0f64, -4.0f64, 8.5f64};
static const u32 flipped[16] = {
    0xc5f80000u32, 0x59220000u32, 0x3f800000u32, 0xcaef8000u32,
    0x57e00000u32, 0x48a60000u32, 0xcac98000u32, 0x582a0000u32,
    0x47c80000u32, 0xcaba8000u32, 0x58880000u32, 0x48000000u32,
    0xcb020000u32, 0x578c0000u32, 0x49300000u32, 0xc5e80000u32};
static const i32 truncated[16] = {
    13, -36, -5, 101, -8, 53, 184, -135, 1, 97, -12, 34, 230, -44, 67, 18};
static const u32 magnitudes[8] = {
    0x3fd00000u32, 0x410c0000u32, 0x3f800000u32, 0x41100000u32,
    0x417c0000u32, 0x40e80000u32, 0x41840000u32, 0x411c0000u32};

static u32 bits_of(in f32 value) {
    union word32 word;
    word.value = value;
    return word.bits;
}

// Counts values below zero and above a limit beside an integer mix.
[[noinline]] global u32 classify(in const f32 *v, in u32 n, in f32 limit) {
    u32 low = 0u32;
    u32 high = 0u32;
    u32 mix = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        const f32 x = v[i];
        mix = mix * 3u32 + i;
        if (x < 0.0f32) low += 1u32;
        if (x > limit) high += 1u32;
    }
    return low * 1000u32 + high * 10u32 + (mix & 7u32);
}

// Bits into a floating register and back.
[[noinline]] global u32 flip(in u32 bits, in f32 scale) {
    union word32 word;
    word.bits = bits ^ 0x80000000u32;
    word.value = word.value * scale + 1.0f32;
    return word.bits + (bits >> 3u32);
}

#if $::has_feature($::feature::mips2)
[[noinline]] global i32 truncate_mix(in f32 x, in i32 k) {
    const i32 t = (i32)(x * 3.0f32);
    return t * 5 + k;
}

[[noinline]] global i32 scaled(in i32 a, in i32 b, in f32 x) {
    const i32 q = a / b;
    const i32 m = a * b;
    const f32 y = x * (f32)q;
    return m + (i32)y;
}
#endif

[[noinline]] global u32 first_at_least(in const f32 *p, in u32 n, in f32 key) {
    for (u32 i = 0u32; i < n; ++i) {
        if (p[i] >= key) return i;
    }
    return n;
}

[[noinline]] global u32 count_between(in const f64 *p, in u32 n, in f64 lo,
                                      in f64 hi) {
    u32 count = 0u32;
    u32 odd = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        if (p[i] > lo && p[i] < hi) count += 1u32;
        odd += i & 1u32;
    }
    return count * 100u32 + odd;
}

[[noinline]] global f32 dot3(in const f32 *a, in const f32 *b, in u32 *count) {
    *count = *count + 3u32;
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The destination may be the source.
[[noinline]] global void smooth(in f32 *dst, in const f32 *src, in u32 n) {
    for (u32 i = 1u32; i < n; ++i) {
        dst[i] = src[i] * 0.5f32 + dst[i - 1u32] * 0.25f32;
    }
}

[[noinline]] global f32 magnitude(in f32 x, in f32 y) {
    f32 a = x;
    if (a < 0.0f32) a = -a;
    f32 b = y;
    if (b < 0.0f32) b = -b;
    return a + b;
}

[[noinline]] global u32 near_zero(in const f32 *p, in u32 n, in f32 eps) {
    u32 hits = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        const f32 d = p[i] - eps;
        if (d < 0.0f32 && -d < eps * 8.0f32) hits += i + 1u32;
    }
    return hits;
}

// The update of `steps` can run between the compare and its branch, also
// past products that may trap.
[[noinline]] global u32 count_products(in const f32 *p, in u32 n, in f32 limit) {
    u32 count = 0u32;
    u32 steps = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        const f32 x = p[i];
        steps = steps * 5u32 + i;
        if (x * x - limit < x) count += 1u32;
    }
    return count * 1000u32 + steps;
}

// A load can separate the two products.
[[noinline]] global f32 cross_z(in const f32 *a, in const f32 *b, in u32 *k) {
    *k = *k + 1u32;
    return a[0] * b[1] - a[1] * b[0];
}

// The load precedes a compare that may trap.
[[noinline]] global f32 pick(in const f32 *p, in f32 a, in f32 b) {
    f32 r = 0.0f32;
    const f32 x = p[3];
    if (a < b) r = x;
    return r + x;
}

// Comparisons as integers, which set a register to 0 or 1 by a branch on
// the compare's condition before MIPS IV.
[[noinline]] global u32 compare_bits(in f32 a, in f32 b, in f64 c, in f64 d) {
    const u32 lt = (u32)(a < b);
    const u32 ne = (u32)(a != b);
    const u32 ge = (u32)(c >= d);
    const u32 eq = (u32)(c == d);
    return lt | ne << 1u32 | ge << 2u32 | eq << 3u32;
}

[[noinline]] global void write_mode(in u32 *dest, in const u32 *data, in u32 scale, in u32 raw) {
    if (data[0] != 0u32) {
        dest[0] = (scale + raw) ^ data[0];
        dest[2] = scale - raw;
    } else {
        dest[1] = data[1];
        dest[3] = raw;
    }
}

global u32 test_entry() {
    u32 data[2] = {19u32, 41u32};
    u32 dest[4] = {0u32, 0u32, 0u32, 0u32};
    write_mode(&dest[0], &data[0], 12u32, 5u32);
    if (dest[0] != (17u32 ^ 19u32) || dest[2] != 7u32 ||
        dest[1] != 0u32 || dest[3] != 0u32) return 41u32;
    data[0] = 0u32;
    write_mode(&dest[0], &data[0], 23u32, 9u32);
    if (dest[1] != 41u32 || dest[3] != 9u32 ||
        dest[0] != (17u32 ^ 19u32) || dest[2] != 7u32) return 42u32;
    if (classify(&samples[0], 16u32, 5.0f32) != 5040u32) return 1u32;
    if (classify(&samples[0], 7u32, 0.0f32) != 2047u32) return 2u32;
    if (classify(&samples[3], 13u32, 10.0f32) != 4026u32) return 3u32;
    for (u32 i = 0u32; i < 16u32; ++i) {
        if (flip(bits_of(samples[i]), samples[15u32 - i]) != flipped[i]) {
            return 100u32 + i;
        }
#if $::has_feature($::feature::mips2)
        if (truncate_mix(samples[i], (i32)i - 7) != truncated[i]) {
            return 200u32 + i;
        }
#endif
    }
    if (first_at_least(&samples[0], 16u32, 7.0f32) != 3u32) return 4u32;
    if (first_at_least(&samples[0], 16u32, 20.0f32) != 16u32) return 5u32;
    if (first_at_least(&samples[1], 15u32, -3.0f32) != 0u32) return 6u32;
    if (first_at_least(&samples[5], 11u32, 12.0f32) != 1u32) return 7u32;
    if (count_between(&wides[0], 12u32, 0.0f64, 9.0f64) != 606u32) return 8u32;
    if (count_between(&wides[0], 12u32, -5.0f64, 2.0f64) != 506u32) return 9u32;
    if (count_between(&wides[2], 10u32, 2.5f64, 100.0f64) != 505u32) return 10u32;
    u32 count = 1u32;
    if (bits_of(dot3(&samples[0], &samples[3], &count)) != 0x413a0000u32) return 11u32;
    if (bits_of(dot3(&samples[6], &samples[9], &count)) != 0x42b50000u32) return 12u32;
    if (count != 7u32) return 13u32;
#if $::has_feature($::feature::mips2)
    if (scaled(1000, 7, 1.5f32) != 7213) return 14u32;
    if (scaled(-365, 12, -2.25f32) != -4313) return 15u32;
    if (scaled(77777, -13, 0.125f32) != -1011848) return 16u32;
    if (scaled(5, 5, 9.0f32) != 34) return 17u32;
#endif
    f32 buffer[16];
    f32 other[16];
    for (u32 i = 0u32; i < 16u32; ++i) {
        buffer[i] = samples[i];
        other[i] = 0.0f32;
    }
    smooth(&buffer[0], &buffer[0], 16u32);
    smooth(&other[0], &samples[0], 16u32);
    u32 sum_a = 0u32;
    u32 sum_b = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) {
        sum_a = sum_a * 31u32 + bits_of(buffer[i]);
        sum_b = sum_b * 31u32 + bits_of(other[i]);
    }
    if (sum_a != 0x7422ff86u32) return 18u32;
    if (sum_b != 0x03be55b4u32) return 19u32;
    for (u32 i = 0u32; i < 8u32; ++i) {
        if (bits_of(magnitude(samples[i], samples[i + 8u32])) != magnitudes[i]) {
            return 300u32 + i;
        }
    }
    if (near_zero(&samples[0], 16u32, 0.25f32) != 28u32) return 20u32;
    if (near_zero(&samples[0], 16u32, 2.0f32) != 69u32) return 21u32;
    if (count_products(&samples[0], 16u32, 4.0f32) != 946815568u32) return 22u32;
    if (count_products(&samples[4], 9u32, 30.0f32) != 127068u32) return 23u32;
    u32 k = 5u32;
    if (bits_of(cross_z(&samples[0], &samples[2], &k)) != 0x41280000u32) return 24u32;
    if (bits_of(cross_z(&samples[9], &samples[12], &k)) != 0xc0f00000u32) return 25u32;
    if (k != 7u32) return 26u32;
    if (bits_of(pick(&samples[0], 1.0f32, 2.0f32)) != 0x41600000u32) return 27u32;
    if (bits_of(pick(&samples[5], 2.0f32, -1.0f32)) != 0x3e000000u32) return 28u32;
    if (compare_bits(1.5f32, -2.25f32, 0.5f64, 0.5f64) != 14u32) return 29u32;
    if (compare_bits(-2.25f32, 1.5f32, -1.25f64, 3.0f64) != 3u32) return 30u32;
    if (compare_bits(7.0f32, 7.0f32, 10.5f64, -7.75f64) != 4u32) return 31u32;
    if (compare_bits(0.0f32, -0.0f32, -0.125f64, -0.125f64) != 12u32) return 32u32;
    return 0u32;
}
