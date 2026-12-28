// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define DEFINE_CLAMP(T) \
[[noinline]] global void clamp_##T(in T *p, in uptr n, in T lo, in T hi) { \
    for (uptr i = 0; i < n; ++i) { \
        const T v = p[i]; \
        p[i] = v < lo ? lo : v > hi ? hi : v; \
    } \
}

DEFINE_CLAMP(i8)
DEFINE_CLAMP(i16)
DEFINE_CLAMP(i32)
DEFINE_CLAMP(i64)
DEFINE_CLAMP(u8)
DEFINE_CLAMP(u16)
DEFINE_CLAMP(u32)
DEFINE_CLAMP(u64)

[[noinline]] global void choose_words(in i32 *dst, in const i32 *src,
                                      in uptr n, in i32 threshold, in i32 replacement) {
    for (uptr i = 0; i < n; ++i) {
        const i32 v = src[i];
        dst[i] = v < threshold ? replacement : v;
    }
}

[[noinline]] global void raise_words(in i32 *dst, in uptr n, in i32 threshold) {
    for (uptr i = 0; i < n; ++i) {
        const i32 v = dst[i];
        dst[i] = v < threshold ? threshold : v;
    }
}

#define DEFINE_CHOOSE(T) \
[[noinline]] global void choose_##T(in T *dst, in const T *src, in uptr n) { \
    for (uptr i = 0; i < n; ++i) { \
        const T x = dst[i]; \
        const T y = src[i]; \
        dst[i] = x <= y ? x : y; \
    } \
}

DEFINE_CHOOSE(f32)
DEFINE_CHOOSE(f64)

[[noinline]] global f32 ordered_dot(in const f32 *a, in const f32 *b, in uptr n) {
    f32 result = -1.0f32;
    for (uptr i = 0; i < n; ++i) result += a[i] * b[i];
    return result;
}

[[noinline]] global f32 ordered_series(in const f32 *a, in const f32 *b, in uptr n) {
    f32 result = -1.0f32;
    for (uptr i = 0; i < n; ++i) {
        const f32 v = b[i];
        result += ((a[i] * v + 1.0f32) * v - 2.0f32) * v + 3.0f32;
    }
    return result;
}

[[noinline]] global f32 ordered_convert(in const i32 *a, in uptr n) {
    f32 result = -1.0f32;
    for (uptr i = 0; i < n; ++i)
        result += (f32)a[i];
    return result;
}

[[noinline]] global f32 short_terms(in const i32 *a) {
    f32 result = 0.0f32;
    for (uptr i = 0; i < 63; ++i) result += (f32)a[i];
    return result;
}

[[noinline]] global f32 long_terms(in const i32 *a) {
    f32 result = 0.0f32;
    for (uptr i = 0; i < 64; ++i) result += (f32)a[i];
    return result;
}

[[noinline]] global f32 ordered_loads(in const f32 *a, in uptr n) {
    f32 result = -1.0f32;
    for (uptr i = 0; i < n; ++i) result += a[i];
    return result;
}

// The low bits cover every scalar and packed remainder after a long prefix.
[[noinline]] global u64 window_sum(in const u64 *p, in uptr suffix) {
    const uptr n = 128 + (suffix & 31);
    u64 total = 19u64;
    for (uptr i = 0; i < n; ++i) total += p[i] ^ i;
    return total;
}

[[noinline]] global u64 short_sum(in const u64 *p, in uptr n) {
    if (n > 3) return 0u64;
    u64 total = 19u64;
    for (uptr i = 0; i < n; ++i) total += p[i] ^ i;
    return total;
}

[[noinline]] global u64 exact_sum(in const u64 *p) {
    u64 total = 19u64;
    for (uptr i = 0; i < 157; ++i) total += p[i] ^ i;
    return total;
}

union representation32 { f32 value; u32 bits; };
union representation64 { f64 value; u64 bits; };
static f32 make_f32(in u32 bits) { union representation32 x; x.bits = bits; return x.value; }
static f64 make_f64(in u64 bits) { union representation64 x; x.bits = bits; return x.value; }
static u32 bits_f32(in f32 value) { union representation32 x; x.value = value; return x.bits; }
static u64 bits_f64(in f64 value) { union representation64 x; x.value = value; return x.bits; }

static volatile uptr lengths[12] = {0, 1, 2, 3, 4, 5, 7, 15, 16, 31, 64, 65};

#define CHECK_CLAMP(T, CODE, BASE, INC) \
{ \
    T values[66]; \
    for (uptr i = 0; i < 66; ++i) values[i] = (T)((BASE) + (i % 5) * (INC)); \
    const T lower = (T)((BASE) + (INC)); \
    const T upper = (T)((BASE) + 3 * (INC)); \
    /* Inverted bounds distinguish the outer select from a max of a min. */ \
    const T lo = (c & 1) != 0 ? upper : lower; \
    const T hi = (c & 1) != 0 ? lower : upper; \
    clamp_##T(values, n, lo, hi); \
    for (uptr i = 0; i < 66; ++i) { \
        const T v = (T)((BASE) + (i % 5) * (INC)); \
        const T expected = i >= n ? v : v < lo ? lo : v > hi ? hi : v; \
        if (values[i] != expected) return CODE; \
    } \
}

static u32 left32[6] = {0u32, 0x80000000u32, 0x7fc01234u32, 0x3f800000u32, 0x40000000u32, 0x3f800000u32};
static u32 right32[6] = {0x80000000u32, 0u32, 0x3f800000u32, 0xff805432u32, 0x3f800000u32, 0x40000000u32};
static u64 left64[6] = {0u64, 0x8000000000000000u64, 0x7ff8000000001234u64, 0x3ff0000000000000u64, 0x4000000000000000u64, 0x3ff0000000000000u64};
static u64 right64[6] = {0x8000000000000000u64, 0u64, 0x3ff0000000000000u64, 0xfff0000000005432u64, 0x3ff0000000000000u64, 0x4000000000000000u64};

global i32 test_main() {
    u64 words[160];
    const volatile u64 *observed = words;
    for (uptr i = 0; i < 160; ++i) words[i] = i * 277u64 + 5u64;
    u64 total = 19u64;
    for (uptr n = 0; n < 160; ++n) {
        if (n <= 3 && short_sum(words, n) != total) return 16;
        if (n >= 128 && window_sum(words, n - 128) != total) return 17;
        if (n == 157 && exact_sum(words) != total) return 18;
        total += observed[n] ^ n;
    }
    i32 values[65];
    f32 a[66], b[66], dot_a[65], dot_b[65];
    f64 aa[66], bb[66];
    i32 overlap[66], expected_overlap[66];
    for (uptr i = 0; i < 65; ++i) {
        dot_a[i] = i % 3 == 0 ? 16777216.0f32 : i % 3 == 1 ? 1.0f32 : -16777216.0f32;
        values[i] = (i32)dot_a[i];
        dot_b[i] = 2.0f32;
    }
    for (uptr c = 0; c < 12; ++c) {
        const uptr n = lengths[c];
        CHECK_CLAMP(i8, 1, -100, 48)
        CHECK_CLAMP(i16, 2, -30000, 14000)
        CHECK_CLAMP(i32, 3, -2000000000, 950000000)
        CHECK_CLAMP(i64, 4, -7000000000000000000i64, 3500000000000000000i64)
        CHECK_CLAMP(u8, 5, 9u8, 60u8)
        CHECK_CLAMP(u16, 6, 9000u16, 14000u16)
        CHECK_CLAMP(u32, 7, 300000000u32, 960000000u32)
        CHECK_CLAMP(u64, 8, 1000000000000000000u64, 4000000000000000000u64)
        for (uptr i = 0; i < 66; ++i) {
            const uptr j = i % 6;
            a[i] = make_f32(left32[j]);
            b[i] = make_f32(right32[j]);
            aa[i] = make_f64(left64[j]);
            bb[i] = make_f64(right64[j]);
            overlap[i] = (i32)i - 5;
            expected_overlap[i] = overlap[i];
        }
        choose_f32(a, b, n);
        choose_f64(aa, bb, n);
        for (uptr i = 0; i < 66; ++i) {
            const uptr j = i % 6;
            const bool left = i >= n || j == 0 || j == 1 || j == 5;
            if (bits_f32(a[i]) != (left ? left32[j] : right32[j])) return 9;
            if (bits_f64(aa[i]) != (left ? left64[j] : right64[j])) return 10;
        }
        // Overlap in both directions, plus an ordinary non-overlapping call.
        const uptr src = c & 1;
        const uptr dst = 1 - src;
        choose_words(overlap + dst, overlap + src, n, 3, 17);
        for (uptr i = 0; i < n; ++i) {
            const i32 v = expected_overlap[i + src];
            expected_overlap[i + dst] = v < 3 ? 17 : v;
        }
        for (uptr i = 0; i < 66; ++i) if (overlap[i] != expected_overlap[i]) return 11;
        choose_words(overlap, expected_overlap, n, 2, 31);
        for (uptr i = 0; i < n; ++i) {
            if (overlap[i] != (expected_overlap[i] < 2 ? 31 : expected_overlap[i])) return 12;
        }
        raise_words(overlap, n, 42);
        for (uptr i = 0; i < n; ++i) {
            const i32 v = expected_overlap[i] < 2 ? 31 : expected_overlap[i];
            if (overlap[i] != (v < 42 ? 42 : v)) return 15;
        }
        const volatile f32 *x = dot_a;
        const volatile f32 *y = dot_b;
        f32 expected_dot = -1.0f32;
        f32 expected_sum = -1.0f32;
        f32 expected_series = -1.0f32;
        for (uptr i = 0; i < n; ++i) {
            expected_dot += x[i] * y[i];
            expected_sum += x[i];
            const f32 v = y[i];
            expected_series += ((x[i] * v + 1.0f32) * v - 2.0f32) * v + 3.0f32;
        }
        if (bits_f32(ordered_dot(dot_a, dot_b, n)) != bits_f32(expected_dot)) return 13;
        if (bits_f32(ordered_series(dot_a, dot_b, n)) != bits_f32(expected_series)) return 20;
        if (bits_f32(ordered_convert(values, n)) != bits_f32(expected_sum)) return 19;
        if (bits_f32(ordered_loads(dot_a, n)) != bits_f32(expected_sum)) return 14;
    }
    return 0;
}
