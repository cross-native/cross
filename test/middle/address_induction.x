// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct body { i32 x; i32 y; i32 z; i32 radius; i32 pad[6]; };
struct r12 { u32 x; u32 y; u32 z; };
struct r16 { u32 x; u32 y; u32 z; u32 w; };
struct r36 { u32 x; u32 pad[8]; };

[[noinline]] global u32 opaque(in u32 x) { return x; }

// The bounds check and the call both need the biased subscript.
[[noinline]] global u32 checked_lane(in const u32 *table, in i32 count, in i32 extent) {
    u32 sum = 0;
    for (i32 i = 0; i < count; ++i) {
        i32 slot = i + 3;
        if (slot >= extent) break;
        sum += opaque(table[slot] + (u32)slot);
    }
    return sum;
}

// In contrast, both the bias and the shift are private to this
// address, even when constant multiplication uses unsigned views.
[[noinline]] global u32 paid_lanes(in const u8 *p) {
    u32 sum = 0;
    for (i32 i = 0; i < 7; ++i) {
        const u8 *q = p + (i + 2) * 4;
        sum += opaque(q[0] + q[1] + q[2] + q[3] + (u32)i);
    }
    return sum;
}

global u32 down(in const struct body *b, in u32 n) {
    u32 c = 0u32;
    for (u32 j = n; j > 0u32; --j) c += (u32)b[j - 1u32].x;
    return c;
}
global u32 from(in const struct body *b, in u32 k, in u32 n) {
    u32 c = 0u32;
    for (u32 j = k; j < n; ++j) c += (u32)b[j].y + (u32)b[j].radius;
    return c;
}
global void reverse_copy(in u32 *d, in const u32 *s) {
    for (u32 i = 0u32; i < 16u32; ++i) d[i] = s[15u32 - i];
}

[[noinline]] global void reverse_bounded(in u8 *dst, in const u8 *src, in uptr n) {
    for (uptr j = 0; j < n; ++j) dst[j] = src[n - 1 - j];
}

[[noinline]] global void reverse_grouped(in u8 *dst, in const u8 *src, in uptr n) {
    for (uptr j = 0; j < (n & ~(uptr)3); j += 4) {
        dst[j] = src[n - 1 - j];
        dst[j + 1] = src[n - 2 - j];
        dst[j + 2] = src[n - (j + 3)];
        dst[j + 3] = src[n - (j + 4)];
    }
}

[[noinline]] global u32 short_up(in const u32 *a, in u32 n) {
    u32 c = 0u32;
    for (u32 i = n & ~3u32; i < n; ++i) c += a[i];
    return c;
}
[[noinline]] global u32 short_down(in const u32 *a, in u32 n) {
    u32 c = 0u32;
    for (u32 i = n; i > (n & ~3u32); --i) c += a[i - 1u32];
    return c;
}
[[noinline]] global u32 short_signed(in const u32 *a, in i32 k, in u32 distance) {
    u32 c = 0u32;
    for (i32 i = k; i < k + (i32)(distance & 3u32); ++i) c += a[i];
    return c;
}
[[noinline]] global u32 after_stride(in const u32 *a, in u32 n) {
    u32 c = 0u32;
    u32 i = 0u32;
    for (; i < (n & ~3u32); i += 4u32) c += a[i];
    for (; i < n; ++i) c += a[i];
    return c;
}

// Narrow unsigned cases cross the sign bit. The references use closed-form
// sums, independently of the transformed loops.
#define COUNTER(T, NAME) \
[[noinline]] global u32 down_##NAME(in const u32 *a, in T n) { \
    u32 c = 0u32; \
    for (T j = n; j > (T)0; --j) c += a[j - (T)1]; \
    return c; \
} \
[[noinline]] global u32 from_##NAME(in const u32 *a, in T k, in T n) { \
    u32 c = 0u32; \
    for (T j = k; j < n; ++j) c += a[j]; \
    return c; \
} \
[[noinline]] global u32 records_##NAME(in struct r12 *a, in const struct r16 *b, in T k, in T n) { \
    u32 c = 0u32; \
    for (T j = k; j < n; ++j) { \
        a[j].y = b[j].x + b[j].w; \
        c += a[j].x + a[j].y + a[j].z; \
    } \
    return c; \
} \
[[noinline]] global u32 reverse_##NAME(in struct r36 *a, in const struct r12 *b, in T n) { \
    u32 c = 0u32; \
    for (T j = n; j > (T)0; --j) { \
        a[j - (T)1].x = b[j - (T)1].x + b[j - (T)1].z; \
        c += a[j - (T)1].x; \
    } \
    return c; \
}
COUNTER(u8, u8)
COUNTER(u16, u16)
COUNTER(u32, u32)
COUNTER(u64, u64)
COUNTER(i8, i8)
COUNTER(i16, i16)
COUNTER(i32, i32)
COUNTER(i64, i64)

#define BOUND_DOWN(T, NAME) \
[[noinline]] global u32 bound_down_##NAME(in const u32 *a, in T k, in T n) { \
    u32 c = 0u32; \
    for (T j = n; j > k; --j) c += a[j - (T)1]; \
    return c; \
}
BOUND_DOWN(i8, i8)
BOUND_DOWN(i16, i16)
BOUND_DOWN(i32, i32)
BOUND_DOWN(i64, i64)

[[noinline]] global u32 mixed(in u32 *d, in const struct r12 *s, in u32 k, in u32 n) {
    u32 c = 0u32;
    for (u32 i = k; i < n; ++i) {
        d[i] = s[31u32 - i].x;
        c += d[i];
    }
    return c;
}
[[noinline]] global u32 mixed_fixed(in u32 *d, in const struct r12 *s, in u32 k) {
    u32 c = 0u32;
    for (u32 i = k; i < 32u32; ++i) {
        d[i] = s[31u32 - i].x;
        c += d[i];
    }
    return c;
}
[[noinline]] global u32 constant_u8(in const struct r12 *s) {
    u32 c = 0u32;
    for (u8 i = (u8)254; i > (u8)0; --i) c += s[i - (u8)1].x;
    return c;
}
[[noinline]] global u32 negative_scale(in const struct r12 *s) {
    u32 c = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) c += s[31u32 - i * 2u32].x;
    return c;
}
[[noinline]] global u32 down_two(in const struct r12 *s) {
    u32 c = 0u32;
    for (u32 i = 32u32; i > 0u32; i -= 2u32) c += s[i - 1u32].x + s[i - 2u32].z;
    return c;
}
[[noinline]] global u32 up_two(in const struct r12 *s) {
    u32 c = 0u32;
    for (u32 i = 2u32; i < 32u32; i += 2u32) c += s[i].x;
    return c;
}
[[noinline]] global u32 down_three(in const struct r12 *s) {
    u32 c = 0u32;
    for (u32 i = 30u32; i > 0u32; i -= 3u32) c += s[i - 1u32].x;
    return c;
}
[[noinline]] global u32 up_three(in const struct r12 *s) {
    u32 c = 0u32;
    for (u32 i = 3u32; i < 30u32; i += 3u32) c += s[i].x;
    return c;
}
[[noinline]] global u32 computed_start(in const u32 *s, in u32 k) {
    u32 c = 0u32;
    for (u32 i = k ^ 3u32; i < 32u32; ++i) c += s[i];
    return c;
}
// The counter does not wrap, but its high unsigned values become negative
// address indices. A pointer's last step ends before the object.
[[noinline]] global u32 sparse_high(in const u32 *a) {
    u32 c = 0u32;
    for (uptr j = 0uptr - 2uptr; j > 0uptr - 6uptr; j -= 2uptr)
        c += a[j - 1uptr];
    return c;
}

// Wraps in the access expression and in the counter must keep their
// integer semantics. Neither loop meets the no-wrap proof.
[[noinline]] global u32 wrapping(in const u32 *s, in u8 k) {
    u32 c = 0u32;
    for (u8 i = k; i != (u8)2; ++i) c += s[(u8)(i + (u8)1)];
    return c;
}
[[noinline]] global u32 signed_from(in const u32 *s, in i32 k, in i32 n) {
    u32 c = 0u32;
    for (i32 i = k; i < n; ++i) c += s[i];
    return c;
}

static u32 scalars[256];
static u32 output[256];
static struct body bodies[40];
static struct r12 a12[256];
static struct r16 a16[256];
static struct r36 a36[256];

[[noinline]] global u32 static_stride() {
    u32 c = 0u32;
    for (u32 i = 0u32; i < 16u32; ++i) c += a12[i * 3u32].x;
    return c;
}

// A member array of a static record: where the loop forms its address
// (loop-invariant motion leaves it there under register pressure, or with
// -fno-move-loop-invariants), the preheader forms it for the recurrence.
struct slots { u32 mask[4]; u32 count; u8 index[48]; };
static struct slots slot_set;

[[noinline]] global u32 member_slots(in u32 n) {
    u32 c = 0u32;
    for (u32 k = 0u32; k < n; ++k) c += opaque(scalars[slot_set.index[k]]);
    return c;
}

#define ELEMENT(T, NAME) \
[[noinline]] global u32 element_down_##NAME(in const T *a, in u32 n) { \
    u32 c = 0u32; \
    for (u32 j = n; j > 0u32; --j) c += (u32)a[j - 1u32]; \
    return c; \
} \
[[noinline]] global u32 element_from_##NAME(in const T *a, in u32 k, in u32 n) { \
    u32 c = 0u32; \
    for (u32 j = k; j < n; ++j) c += (u32)a[j]; \
    return c; \
} \
[[noinline]] global void element_reverse_##NAME(in T *d, in const T *a) { \
    for (u32 j = 0u32; j < 40u32; ++j) d[j] = a[39u32 - j]; \
}
ELEMENT(u8, u8)
ELEMENT(u16, u16)
ELEMENT(u64, u64)
static u8 small8[40];
static u16 small16[40];
static u64 small64[40];
static u8 result8[40];
static u16 result16[40];
static u64 result64[40];

u32 sum(in u32 k, in u32 n) {
    if (k >= n) return 0u32;
    return (n - k) * (3u32 * (k + n - 1u32) + 2u32) / 2u32;
}

#define CHECK(T, NAME, TOP) \
    for (u32 t = 0u32; t < 7u32; ++t) { \
        u32 n = opaque(t == 0u32 ? 0u32 : t == 1u32 ? 1u32 : t == 2u32 ? 32u32 : TOP); \
        u32 k = opaque(t == 3u32 ? n : t == 4u32 ? n + 1u32 : t == 5u32 ? n - 1u32 : 0u32); \
        if (down_##NAME(scalars, (T)n) != sum(0u32, n)) return 21u32; \
        if (from_##NAME(scalars, (T)k, (T)n) != sum(k, n)) return 22u32; \
        u32 expected = k < n ? (n - k) * (16u32 * (k + n - 1u32) + 20u32) / 2u32 : 0u32; \
        if (records_##NAME(a12, a16, (T)k, (T)n) != expected) return 23u32; \
        if (reverse_##NAME(a36, a12, (T)n) != n * (8u32 * (n - 1u32) + 8u32) / 2u32) return 24u32; \
    }

#include "partition_walks.x"

[[noinline]] global u32 nested_strides(in u32 seed) {
    u32 left[88];
    u32 right[104];
    for (u32 i = 0; i < 88u32; ++i) left[i] = i + seed;
    for (u32 i = 0; i < 104u32; ++i) right[i] = i * 3u32 - seed;
    u32 sum = 0;
    for (u32 row = 0; row < 8u32; ++row) {
        for (u32 col = 0; col < 8u32; ++col) {
            sum = sum * 33u32 + (left[row * 11u32 + col] ^ right[col * 13u32 + row]);
        }
    }
    return sum;
}

[[noinline]] global u32 strided_displacement(in const u32 *values) {
    u32 sum = 0;
    for (u32 i = 0; i < 4u32; ++i) sum = sum * 33u32 + values[i * 8193u32];
    return sum;
}

[[noinline]] global f32 strided_group(in const f32 *values) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < 16u32; ++i) sum += values[13u32 * i];
    return sum;
}

[[noinline]] global u32 wrapping_lanes(in const u32 *values, in u8 start) {
    u32 sum = 0;
    for (u32 i = 0; i < 8u32; ++i) {
        sum = sum * 5u32 + values[(u8)((u32)start + 13u32 * i)];
    }
    return sum;
}

[[noinline]] global u32 changing_bound(in const u32 *bound, in u32 *update) {
    u32 result = 0;
    for (u32 i = 0; i < *bound; ++i) {
        result += i + 1u32;
        *update = 1u32;
    }
    return result;
}

// A device's words are written once each, in order.
[[noinline]] global void device_fill(in volatile u32 *words, in u32 value) {
    for (u32 i = 0u32; i < 64u32; ++i) words[i] = value ^ i;
}
[[noinline]] global u32 device_sum(in const volatile struct r12 *records, in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += records[i].x;
    return sum;
}

static u32 far_elements[24580];

// One stream starts at its base, the others at the initial index.
[[noinline, runtime_only]]
global void delayed_stream(in u8 *dst, in const u8 *in1, in uptr first, in uptr count) {
    for (uptr i = first; i < count; ++i)
        dst[i] = (u8)(in1[i] + dst[i - first]);
}

[[noinline, runtime_only]]
global void guarded_stream(in u8 *dst, in const u8 *in1, in const u8 *in2, in uptr first, in uptr count, in bool enable) {
    if (enable) {
        for (uptr i = first; i < count; ++i)
            dst[i] = (u8)(in1[i] + in2[i] + dst[i - first]);
    }
}

global u32 test_entry() {
    u8 stream_data[12];
    u8 units[12];
    for (uptr k = 0; k < 12; ++k) {
        stream_data[k] = 2;
        units[k] = 1;
    }
    delayed_stream(stream_data, units, 3, 12);
    // Neither the skipped nor the empty walk can change the prefix.
    guarded_stream(stream_data, units, units, 4, 12, 0);
    guarded_stream(stream_data, units, units, 6, 4, 1);
    for (uptr k = 0; k < 12; ++k)
        if (stream_data[k] != (u8)(2 + k / 3)) return 33u32;
    guarded_stream(stream_data, units, units, 4, 12, 1);
    if (stream_data[4] != 4 || stream_data[7] != 5 || stream_data[8] != 6 || stream_data[11] != 7)
        return 34u32;
    const u32 seed = opaque(41u32);
    u32 expected_nested = 0;
    for (u32 i = 0; i < 64u32; ++i) {
        u32 row = i >> 3;
        u32 col = i & 7u32;
        expected_nested = expected_nested * 33u32 +
            ((row * 11u32 + col + seed) ^ ((col * 13u32 + row) * 3u32 - seed));
    }
    if (nested_strides(seed) != expected_nested) return 34u32;
    far_elements[0] = 1u32;
    far_elements[8193] = 2u32;
    far_elements[16386] = 3u32;
    far_elements[24579] = 4u32;
    if (strided_displacement(far_elements) != 38218u32) return 35u32;
    f32 samples[196];
    for (u32 i = 0; i < 196u32; ++i) samples[i] = (f32)(i + seed);
    if (strided_group(samples) != (f32)(1560u32 + seed * 16u32)) return 39u32;
    for (u32 i = 0; i < 256u32; ++i) scalars[i] = i;
    if (checked_lane(scalars, 10, 6) != 24u32 || checked_lane(scalars, 2, 10) != 14u32 ||
        checked_lane(scalars, 10, 3) != 0u32) return 41u32;
    u32 expected_wrapped = 0;
    for (u32 i = 0; i < 8u32; ++i) {
        expected_wrapped = expected_wrapped * 5u32 + ((250u32 + 13u32 * i) & 255u32);
    }
    if (wrapping_lanes(scalars, (u8)opaque(250u32)) != expected_wrapped) return 40u32;
    u32 bound = opaque(0u32);
    u32 other = opaque(0u32);
    if (changing_bound(&bound, &bound) != 0u32 || bound != 0u32) return 36u32;
    bound = opaque(6u32);
    if (changing_bound(&bound, &bound) != 1u32 || bound != 1u32) return 37u32;
    bound = opaque(6u32);
    if (changing_bound(&bound, &other) != 21u32 || other != 1u32) return 38u32;
    if (check_walks() != 0u32) return 30u32;
    for (u32 i = 0u32; i < 256u32; ++i) {
        scalars[i] = 3u32 * i + 1u32;
        output[i] = 0u32;
        a12[i].x = 3u32 * i + 1u32;
        a12[i].y = 0u32;
        a12[i].z = 5u32 * i + 3u32;
        a16[i].x = 2u32 * i + 2u32;
        a16[i].w = 6u32 * i + 4u32;
        a36[i].x = 0u32;
    }
    for (u32 i = 0u32; i < 40u32; ++i) {
        small8[i] = (u8)(3u32 * i + 1u32);
        small16[i] = (u16)(3u32 * i + 1u32);
        small64[i] = (u64)(3u32 * i + 1u32);
    }
    if (paid_lanes(small8) != 1855u32) return 42u32;
#define CHECK_ELEMENT(NAME, ARRAY) \
    for (u32 n = 0u32; n <= 40u32; ++n) { \
        if (element_down_##NAME(ARRAY, opaque(n)) != sum(0u32, n)) return 13u32; \
        for (u32 k = 0u32; k <= 40u32; ++k) { \
            if (element_from_##NAME(ARRAY, opaque(k), opaque(n)) != sum(k, n)) return 14u32; \
        } \
    }
    CHECK_ELEMENT(u8, small8)
    CHECK_ELEMENT(u16, small16)
    CHECK_ELEMENT(u64, small64)
    element_reverse_u8(result8, small8);
    element_reverse_u16(result16, small16);
    element_reverse_u64(result64, small64);
    for (u32 i = 0u32; i < 40u32; ++i) {
        u32 expected = 3u32 * (39u32 - i) + 1u32;
        if ((u32)result8[i] != expected || (u32)result16[i] != expected ||
            (u32)result64[i] != expected) return 15u32;
    }
    for (u32 n = 0u32; n <= 40u32; ++n) {
        for (u32 i = 0u32; i < 40u32; ++i) result8[i] = 0;
        reverse_bounded(result8, small8, (uptr)opaque(n));
        for (u32 i = 0u32; i < 40u32; ++i) {
            if (result8[i] != (i < n ? small8[n - 1u32 - i] : 0)) return 31u32;
            result8[i] = 0;
        }
        reverse_grouped(result8, small8, (uptr)opaque(n));
        for (u32 i = 0u32; i < 40u32; ++i) {
            if (result8[i] != (i < (n & ~3u32) ? small8[n - 1u32 - i] : 0)) return 32u32;
            result8[i] = small8[i];
        }
        reverse_bounded(result8, result8, (uptr)opaque(n));
        for (u32 i = 0u32; i < n; ++i) {
            u32 mirror = n - 1u32 - i;
            if (result8[i] != small8[i > mirror ? i : mirror]) return 33u32;
        }
    }
    for (u32 i = 0u32; i < 40u32; ++i) {
        bodies[i].x = (i32)(3u32 * i + 1u32);
        bodies[i].y = (i32)(5u32 * i + 2u32);
        bodies[i].radius = (i32)(7u32 * i + 3u32);
    }
#define CHECK_BOUND(T, NAME) \
    if (bound_down_##NAME(scalars + 128u32, (T)(0 - (i32)opaque(128u32)), (T)(0 - (i32)opaque(1u32))) != sum(0u32, 127u32)) return 17u32; \
    if (bound_down_##NAME(scalars + 128u32, (T)(0 - (i32)opaque(128u32)), (T)(0 - (i32)opaque(127u32))) != 1u32) return 18u32; \
    if (bound_down_##NAME(scalars + 128u32, (T)(0 - (i32)opaque(128u32)), (T)(0 - (i32)opaque(128u32))) != 0u32) return 19u32; \
    if (bound_down_##NAME(scalars + 128u32, (T)(0 - (i32)opaque(1u32)), (T)(0 - (i32)opaque(128u32))) != 0u32) return 20u32;
    CHECK_BOUND(i8, i8)
    CHECK_BOUND(i16, i16)
    CHECK_BOUND(i32, i32)
    CHECK_BOUND(i64, i64)
    if (sparse_high(scalars + 5u32) != 8u32) return 25u32;
    for (u32 k = 0u32; k < 48u32; ++k) slot_set.index[k] = (u8)(k + 3u32);
    for (u32 n = 0u32; n <= 48u32; ++n) {
        if (member_slots(opaque(n)) != sum(3u32, n + 3u32)) return 29u32;
    }
    if (static_stride() != 1096u32) return 16u32;
    CHECK(u8, u8, 254u32)
    CHECK(u16, u16, 254u32)
    CHECK(u32, u32, 254u32)
    CHECK(u64, u64, 254u32)
    CHECK(i8, i8, 126u32)
    CHECK(i16, i16, 254u32)
    CHECK(i32, i32, 254u32)
    CHECK(i64, i64, 254u32)
    for (u32 n = 0u32; n <= 40u32; ++n) {
        if (down(bodies, opaque(n)) != sum(0u32, n)) return 1u32;
        for (u32 k = 0u32; k <= 40u32; ++k) {
            u32 expected = k < n ? (n - k) * (6u32 * (k + n - 1u32) + 5u32) : 0u32;
            if (from(bodies, opaque(k), opaque(n)) != expected) return 2u32;
        }
    }
    for (u32 n = 0u32; n <= 40u32; ++n) {
        u32 expected = sum(n & ~3u32, n);
        if (short_up(scalars, opaque(n)) != expected ||
            short_down(scalars, opaque(n)) != expected) return 26u32;
        for (u32 k = 0u32; k <= 32u32; ++k) {
            if (short_signed(scalars, (i32)opaque(k), opaque(n)) != sum(k, k + (n & 3u32))) return 27u32;
        }
        u32 count = n / 4u32;
        if (after_stride(scalars, opaque(n)) != expected + count * (6u32 * count - 5u32)) return 28u32;
    }
    reverse_copy(output, scalars);
    for (u32 i = 0u32; i < 16u32; ++i) if (output[i] != scalars[15u32 - i]) return 3u32;
    for (u32 n = 0u32; n <= 32u32; ++n) {
        for (u32 k = 0u32; k <= 32u32; ++k) {
            u32 expected = k < n ? (n - k) * (188u32 - 3u32 * (k + n - 1u32)) / 2u32 : 0u32;
            if (mixed(output, a12, opaque(k), opaque(n)) != expected) return 4u32;
            for (u32 i = k; i < n; ++i) if (output[i] != a12[31u32 - i].x) return 5u32;
        }
    }
    for (u32 k = 0u32; k <= 32u32; ++k) {
        if (mixed_fixed(output, a12, opaque(k)) != (32u32 - k) * (95u32 - 3u32 * k) / 2u32) return 9u32;
    }
    if (down_three(a12) != 475u32 || up_three(a12) != 414u32) return 11u32;
    for (u32 k = 0u32; k <= 32u32; ++k) {
        if (computed_start(scalars, opaque(k)) != sum(k ^ 3u32, 32u32)) return 12u32;
    }
    if (constant_u8(a12) != sum(0u32, 254u32)) return 10u32;
    if (negative_scale(a12) != 784u32 || down_two(a12) != 2032u32 || up_two(a12) != 735u32) return 6u32;
    if (wrapping(scalars, (u8)opaque(254u32)) != 778u32) return 7u32;
    if (signed_from(scalars + 128u32, -(i32)opaque(128u32), -(i32)opaque(1u32)) != sum(0u32, 127u32)) return 8u32;
    device_fill(output, opaque(5u32));
    for (u32 i = 0u32; i < 64u32; ++i) if (output[i] != (i ^ 5u32)) return 31u32;
    if (device_sum(a12, opaque(0u32)) != 0u32 || device_sum(a12, opaque(255u32)) != constant_u8(a12) + a12[254].x)
        return 32u32;
    return 0u32;
}
global u32 test_main() { return test_entry(); }
