// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[8];
global u32 weights[4];

// The loop becomes straight-line code, whose reads of the weights take the
// values stored before it.
global u32 weighted() {
    weights[0] = 3u32;
    weights[1] = 5u32;
    weights[2] = 7u32;
    weights[3] = 11u32;
    u32 total = 0u32;
    for (u32 i = 0u32; i < 4u32; ++i) total = (total ^ table[i]) * weights[i];
    return total;
}

// A search whose exit test reads the array it indexes makes at most as many
// passes as the array has elements: with -floop-bounds-from-extents it
// becomes straight-line code, one test per element, and the last pass
// leaves without a test.
global u32 searched(in u32 full) {
    u32 i = 0u32;
    while (table[i] == full) ++i;
    return i;
}

static const f32 square[4][3] = {
    {-8.0f32, -8.0f32, 0.0f32},
    {8.0f32, -8.0f32, 0.0f32},
    {8.0f32, 8.0f32, 0.0f32},
    {-8.0f32, 8.0f32, 0.0f32},
};

// Four corners from a constant table through a 3x4 matrix. The table
// entries fold in each copy, which keeps the matrix loads, six
// multiplications, six additions, the conversions and stores, and the
// visibility test: four copies keep about 140 operations, which -O3 allows
// and -O2 does not.
global u32 corners(in const f32 *m, in i16 *points) {
    u32 visible = 0u32;
    for (u32 v = 0u32; v < 4u32; ++v) {
        const f32 x = square[v][0];
        const f32 y = square[v][1];
        const f32 z = square[v][2];
        const f32 cx = m[0] * x + m[1] * y + m[2] * z + m[3];
        const f32 cy = m[4] * x + m[5] * y + m[6] * z + m[7];
        const i16 px = (i16)(i32)cx;
        const i16 py = (i16)(i32)cy;
        points[2u32 * v] = px;
        points[2u32 * v + 1u32] = py;
        if (px >= 0 && px < 320) visible = visible + 1u32;
    }
    return visible;
}

// Each copy keeps a load, an exclusive or, a multiplication, and an
// addition, while the index and the address fold: 64 copies keep 256
// operations.
global u32 mixed(in u32 factor) {
    u32 total = 1u32;
    for (u32 i = 0u32; i < 64u32; ++i) total = (total ^ table[i & 7u32]) * factor + i;
    return total;
}

// Seventeen passes that keep four operations each: one pass more than the
// default -fpeel-times allows.
global u32 seventeen(in u32 factor) {
    u32 total = 1u32;
    for (u32 i = 0u32; i < 17u32; ++i) total = (total ^ table[i & 7u32]) * factor + i;
    return total;
}

// Digits written until the quotient is zero, bounded by the extent of
// `digits`, leave into the padding loop's header, which the digit loop does
// not own.
global u32 padded_digits(in u32 value, in u32 width) {
    u8 digits[10];
    u32 count = 0u32;
    do {
        digits[count] = (u8)(48u32 + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    while (count < width) {
        digits[count] = 48u8;
        ++count;
    }
    u32 hash = count;
    for (u32 k = 0u32; k < count; ++k) hash = hash * 31u32 + (u32)digits[k];
    return hash;
}
