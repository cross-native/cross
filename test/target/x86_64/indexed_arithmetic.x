// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Row { i64 key; u32 values[10]; };
[[abi("sysv_abi"), noinline]] global void add_neighbors(in struct Row *p, in struct Row *q, in uptr i) {
    p->values[i] += q->values[i];
    p->values[i+1] += q->values[i+1];
}

[[noinline]] global u64 sum_offset(in u64 x, in u64 y) { return (x - 101u64) + y; }
[[noinline]] global u32 sum_wrap(in u32 x, in u32 y) { return (x + 0x80000000u32) + y; }
[[noinline]] global u64 sum_large(in u64 x, in u64 y) { return (x + 0x80000000u64) + y; }
[[noinline]] global u64 offset_product(in u64 x, in u64 y) { return (x * 5u64 + 7u64) + y; }
[[noinline]] global u64 offset_loaded(in u64 x, in const u64* data, in uptr i) {
    return (x + 7u64) + data[i];
}
[[noinline]] global void store_constants(in u64* dst, in uptr i) {
    dst[i] = 0xfffffffffffffff1u64;
    dst[i+1] = 0x1234567887654321u64;
    ((u32*)dst)[i+6] = 0u32;
    ((u16*)dst)[i+16] = 0xfffdu16;
    ((u8*)dst)[i+48] = 0xedu8;
}
[[noinline]] global f64 offset_zero(in u64 n, in f64 x) {
    return x + ((n & 4u64) == 0u64 ? 0.75 : -0.5);
}
[[abi("sysv_abi")]] global u32 checked_scalars(in u64 x, in u64 y, in u64* dst) {
    store_constants(dst, 0);
    if (sum_offset(x, y) != x + y - 101u64) return 1;
    if (sum_wrap((u32)x, (u32)y) != (u32)(x + y + 0x80000000u64)) return 2;
    if (sum_large(x, y) != x + y + 0x80000000u64) return 3;
    if (offset_product(x, y) != 5u64 * x + y + 7u64) return 4;
    if (offset_loaded(x, dst, 1) != dst[1] + x + 7u64) return 5;
    return 0;
}
[[abi("sysv_abi")]] global f64 checked_offset(in u64 n, in f64 x) { return offset_zero(n, x); }

typedef u64 qwords4 [[vector_size(32)]];
[[noinline]] global void lane_offsets(in u64 base, in qwords4 *dest) {
    qwords4 v = base;
    v[1] = base + 11u64;
    v[2] = base + 0xffffffffffffffefu64;
    v[3] = 0x1984u64 + base;
    *dest = v;
}
[[noinline]] global u64 indexed_limit(in const u64 *p, in uptr n, in uptr rounds) {
    u64 result = 0;
    for (uptr r = 0; r < rounds; ++r) {
        for (uptr i = 0; i < n; ++i) {
            u64 x = p[i] + r;
            if (x < 0x2000000000000061u64) x = 0x2000000000000061u64;
            if (x > 0xdc00000000000004u64) x = 0xdc00000000000004u64;
            result += x ^ i;
        }
    }
    return result;
}

[[abi("sysv_abi")]] global void checked_offsets(in u64 base, in u64 other, in qwords4 *dest) {
    lane_offsets(base, dest);
    qwords4 mixed = base;
    mixed[3] = other + 13u64;
    mixed[1] = base + 5u64;
    dest[1] = mixed;
}

[[abi("sysv_abi")]] global u64 checked_limit(in const u64 *data, in uptr n, in uptr rounds) {
    return indexed_limit(data, n, rounds);
}

[[noinline]] global void qword_scale(in const qwords4* input, in qwords4* output) {
    *output = *input * 0xfedbca9876543210u64;
}
[[noinline]] global void qword_scale_left(in const qwords4* input, in qwords4* output) {
    *output = 0x0000000100000007u64 * *input;
}
[[noinline]] global void qword_scale_word(in const qwords4* input, in qwords4* output) {
    *output = *input * 29u64;
}
[[abi("sysv_abi")]] global void checked_scales(in const qwords4* p, in qwords4* outp) {
    qword_scale(p, outp);
    qword_scale_left(p, outp + 1);
    qword_scale_word(p, outp + 2);
}

typedef f64 double4 [[vector_size(32)]];
[[noinline]] global double4 difference(in double4 a, in f64* b, in uptr k) {
    return a - *((double4*)(b + k));
}
[[noinline]] global double4 quotient4(in double4 a, in f64* b, in uptr k) {
    return a / *((double4*)(b + k));
}
[[noinline]] global double4 reused(in double4 a, in f64* b, in uptr k) {
    const double4 v = *((double4*)(b + k));
    return (a / v) + v;
}
[[noinline]] global double4 before_store(in double4 a, in f64* b, in uptr k, in f64* dst) {
    const double4 v = *((double4*)(b + k));
    *dst = 2.0;
    return a - v;
}
[[abi("sysv_abi")]] global void checked_packed(in f64* a, in f64* b, in uptr k, in double4* result) {
    const double4 v = *((double4*)a);
    result[0] = difference(v, b, k);
    result[1] = quotient4(v, b, k);
    result[2] = reused(v, b, k);
    result[3] = before_store(v, b, k, b + k);
}
[[noinline]] global double4 contracted(in double4 a, in double4 c, in f64* b, in uptr k) {
    return a * *((double4*)(b + k)) + c;
}

[[noinline]] global u64 bounded_offset(in u64 value) {
    return (value & 0x00ffff00u64) + 255u64;
}
[[noinline]] global u64 crossing_offset(in u64 value) {
    return (value & 0xffffff00u64) + 256u64;
}
[[abi("sysv_abi")]] global u64 checked_bounds(in u64 value) {
    const u64 first = bounded_offset(value);
    const u64 second = crossing_offset(value);
    return (first * 17u64) ^ second ^ value;
}

[[noinline]] global u64 shared_offset(in u64 key, in const u32* a, in const u32* b) {
    const u32 j = (u32)key + 1u32;
    return ((u64)a[j] ^ (u64)b[j]) + (u64)j + key;
}
[[abi("sysv_abi")]] global u64 checked_shared_offset(in u64 key, in const u32* a, in const u32* b) {
    return shared_offset(key, a, b);
}
[[noinline]] global u64 neighboring_words(in const u64* data, in u32 count) {
    u64 total = 0u64;
    for (u32 i = 0u32; i < count; ++i) total += data[i + 2u32];
    return total;
}
[[noinline]] global u64 wrapping_neighbor(in const u64* data, in u32 i, in u64 keep) {
    const u32 next = i + 1u32;
    return (data[next] + keep) ^ (u64)i;
}
[[abi("sysv_abi")]] global u64 checked_neighbors(in const u64* p, in u32 count, in u64 keep) {
    const u64 total = neighboring_words(p, count);
    return total ^ wrapping_neighbor(p, 0xffffffffu32, keep);
}

[[abi("sysv_abi"), noinline]] global u32 shifted_field(in u32 input) {
    return (input >> 12) & 0xfffffu32;
}
[[abi("sysv_abi"), noinline]] global u32 partial_field(in u32 input) {
    return (input >> 12) & 0x7ffffu32;
}

[[abi("sysv_abi"), noinline]] global u64 offset_readers(in u64 key, in const u32* table) {
    const u32 a = (u32)key;
    const u32 b = a + 1u32;
    return (u64)table[a & 3u32] + (u64)table[b & 3u32] + (u64)a + (u64)b + key;
}
[[abi("sysv_abi"), noinline]] global u32 scaled_dword(in u32 a, in u32 b) {
    const u32 twice = b + b;
    return a + (twice + twice);
}

[[abi("sysv_abi"), noinline]] global u64 narrow_shift_left(in const u64* input, in u64* result, in uptr count) {
    u64 sum = 0;
    for (uptr i = 0; i < count; ++i) {
        const u64 value = (input[i] & 0x1fff1fff1fff1fffu64) << 3;
        result[i] = value;
        sum += value;
    }
    return sum;
}

[[abi("sysv_abi"), noinline]] global u64 narrow_shift_right(in const u64* input, in u64* result, in uptr count) {
    u64 sum = 0;
    for (uptr i = 0; i < count; ++i) {
        const u64 value = (0xfffffff0fffffff0u64 & input[i]) >> 4;
        result[i] = value;
        sum += value;
    }
    return sum;
}

[[abi("sysv_abi"), noinline]] global u64 partial_shift_mask(in const u64* input, in u64* result, in uptr count) {
    u64 sum = 0;
    for (uptr i = 0; i < count; ++i) {
        const u64 value = (input[i] & 0x0fff1fff1fff1fffu64) << 3;
        result[i] = value;
        sum += value;
    }
    return sum;
}

[[abi("sysv_abi"), noinline]] global u64 scaled_rotation_steps(in u64 value, in u32 a) {
    for (u32 i = 0u32; i < 3u32; ++i) value = $::rotr(value << (a & 63u32), a * 9u32 + 0xc09e3707u32);
    return value;
}
