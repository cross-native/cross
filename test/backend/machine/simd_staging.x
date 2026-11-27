// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 u32x16 [[ext_vector_type(16)]];
typedef i32 i32x16 [[ext_vector_type(16)]];
typedef u64 u64x2 [[ext_vector_type(2)]];
typedef i64 i64x2 [[ext_vector_type(2)]];
typedef u64 u64x4 [[ext_vector_type(4)]];
typedef u32 u32x8 [[ext_vector_type(8)]];
typedef f32 f32x8 [[ext_vector_type(8)]];
typedef f32 f32x16 [[ext_vector_type(16)]];
typedef f64 f64x8 [[ext_vector_type(8)]];
typedef f64 f64x2 [[ext_vector_type(2)]];

global u32x16 simd_words[2];
global u64x2 simd_quads[2];
global f32x16 simd_singles[2];
global f64x8 simd_doubles;
global u64x4 simd_halfwords[2];
global u32x8 simd_word_octet;
global i32x16 simd_masks[3];
global i64x2 simd_mask_quad;
global f32x8 simd_octets[2];
global f64x2 simd_pairs[2];
global f32 simd_table[8];
global f32 simd_lane_output[8];

[[noinline, runtime_only]] global void simd_compare() {
    register u32x16 left = simd_words[0];
    register u32x16 right = simd_words[1];
    simd_masks[0] = left <= right;
    simd_masks[1] = left != right;
    simd_masks[2] = simd_singles[0] > simd_singles[1];
    simd_mask_quad = simd_quads[0] < simd_quads[1];
}

[[noinline, runtime_only]] global void simd_shuffle() {
    register u64x4 words = simd_halfwords[0];
    simd_halfwords[1] = ((words & 0x00ff00ff00ff00ffu64) << 8u64) |
                        ((words & 0xff00ff00ff00ff00u64) >> 8u64);
}

[[noinline, runtime_only]] global f32 simd_lanes(in uptr lane, in f32 element) {
    register f32x8 data = simd_octets[0];
    data[lane] = element;
    simd_octets[1] = data;
    return data[lane] + data[6];
}

[[noinline, runtime_only]] global void simd_insert_pair(in f64 element) {
    register f64x2 data = simd_pairs[0];
    data[1] = element;
    simd_pairs[1] = data;
}

[[noinline, runtime_only]] global void simd_broadcast_lane(in uptr index) {
    register f32x8 all_lanes = simd_table[index];
    register f32x8 values = simd_octets[0] + all_lanes;
    simd_lane_output[index] = values[1];
}

[[noinline, runtime_only]] global u32 simd_reduce_words(in u32 seed) {
    register u32x16 data = simd_words[0];
    return seed ^ data[0] ^ data[1] ^ data[2] ^ data[3] ^ data[4] ^ data[5] ^
           data[6] ^ data[7] ^ data[8] ^ data[9] ^ data[10] ^ data[11] ^
           data[12] ^ data[13] ^ data[14] ^ data[15];
}

[[noinline, runtime_only]] global f64 simd_reduce_doubles(in f64 seed) {
    register f64x8 data = simd_doubles;
    return seed + data[0] + data[1] + data[2] + data[3] +
           data[4] + data[5] + data[6] + data[7];
}

[[noinline, runtime_only]] global u32 simd_reduce_octet(in u32 seed) {
    register u32x8 data = simd_word_octet;
    return seed ^ data[0] ^ data[1] ^ data[2] ^ data[3] ^
           data[4] ^ data[5] ^ data[6] ^ data[7];
}
