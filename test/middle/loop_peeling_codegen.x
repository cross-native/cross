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

// Each copy keeps an exclusive or, a multiplication and an addition.
// The indices fold and every eight passes repeat the same eight loads,
// so 64 copies keep 200 operations.
global u32 mixed(in u32 factor) {
    u32 total = 1u32;
    for (u32 i = 0u32; i < 64u32; ++i) total = (total ^ table[i & 7u32]) * factor + i;
    return total;
}

// Seventeen passes share eight loads and keep 59 operations. The count is
// one pass more than the default -fpeel-times allows.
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

// Copies of a peeled loop read what earlier copies or the code before the
// loop stored. In `forwarded_product`, every copy multiplies a view entry by
// the stored zeros and one of `forwarded_model`, and the equal products
// merge. In `forwarded_transform`, a view stored before the loop, a model
// that each pass places, and their product, which four vertices read,
// forward from their stores in every pass.
global f32 forwarded_view[4];
global f32 forwarded_model[4];
global f32 forwarded_products[16];

[[noinline]] global void forwarded_product() {
    forwarded_model[0] = 0.0f32;
    forwarded_model[1] = 0.0f32;
    forwarded_model[2] = 0.0f32;
    forwarded_model[3] = 1.0f32;
    for (u32 i = 0u32; i < 4u32; ++i) {
        for (u32 j = 0u32; j < 4u32; ++j) {
            forwarded_products[i * 4u32 + j] =
                forwarded_view[i] * forwarded_model[j];
        }
    }
}

struct forwarded_matrix { f32 m[4][4]; };

static struct forwarded_matrix view_matrix;
static struct forwarded_matrix model_matrix;
static struct forwarded_matrix world_matrix;
static const f32 quad_corners[4][3] = {
    {-8.0f32, -8.0f32, 0.0f32}, {8.0f32, -8.0f32, 0.0f32},
    {8.0f32, 8.0f32, 0.0f32}, {-8.0f32, 8.0f32, 0.0f32},
};

static void forwarded_multiply(in struct forwarded_matrix *result,
                               in const struct forwarded_matrix *a,
                               in const struct forwarded_matrix *b,
                               in u32 size) {
    for (u32 i = 0u32; i < size; ++i) {
        for (u32 j = 0u32; j < size; ++j) {
            result->m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] +
                              a->m[i][2] * b->m[2][j] + a->m[i][3] * b->m[3][j];
        }
    }
}

static f32 forwarded_project(in f32 c, in f32 s, in f32 tx, in f32 ty,
                             in u32 passes, in u32 size) {
    for (u32 i = 0u32; i < size; ++i) {
        for (u32 j = 0u32; j < size; ++j) {
            view_matrix.m[i][j] = i == j ? 1.0f32 : 0.0f32;
        }
    }
    view_matrix.m[0][0] = c;
    view_matrix.m[0][2] = -s;
    view_matrix.m[2][0] = s;
    view_matrix.m[2][2] = c;
    view_matrix.m[2][3] = 320.0f32;
    f32 total = 0.0f32;
    for (u32 n = 0u32; n < passes; ++n) {
        for (u32 i = 0u32; i < size; ++i) {
            for (u32 j = 0u32; j < size; ++j) {
                model_matrix.m[i][j] = i == j ? c : 0.0f32;
            }
        }
        model_matrix.m[0][3] = tx + (f32)n;
        model_matrix.m[1][3] = ty;
        forwarded_multiply(&world_matrix, &view_matrix, &model_matrix, size);
        for (u32 v = 0u32; v < size; ++v) {
            const f32 x = quad_corners[v][0];
            const f32 y = quad_corners[v][1];
            const f32 z = quad_corners[v][2];
            const f32 cx = world_matrix.m[0][0] * x + world_matrix.m[0][1] * y +
                           world_matrix.m[0][2] * z + world_matrix.m[0][3];
            const f32 cy = world_matrix.m[1][0] * x + world_matrix.m[1][1] * y +
                           world_matrix.m[1][2] * z + world_matrix.m[1][3];
            const f32 cz = world_matrix.m[2][0] * x + world_matrix.m[2][1] * y +
                           world_matrix.m[2][2] * z + world_matrix.m[2][3];
            total = total + cx / cz + cy / cz;
        }
    }
    return total;
}

[[noinline]] global f32 forwarded_transform(in f32 c, in f32 s, in f32 tx,
                                            in f32 ty, in u32 passes) {
    return forwarded_project(c, s, tx, ty, passes, 4u32);
}

global u8 digits[12];

// A value below 60 has at most two digits: the bounds of the value decide
// the exit test of the second pass, so the loop becomes two copies, the
// first keeping its test, at -O2.
global u32 minute_digits(in u32 t) {
    u32 value = (t / 60u32) % 60u32;
    u32 count = 0u32;
    do {
        digits[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    return count;
}

// Any u32 has at most ten digits. The array extent also bounds the loop
// and allows both speed presets to price the copies after folding.
global u32 word_digits(in u32 value) {
    u32 count = 0u32;
    do {
        digits[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    return count;
}

global void observe(in u32 value);

// A pass that makes a call costs more than the loop's control, so the loop
// stays one loop: its copies would keep more operations than it has.
global u32 observed(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 4u32; ++i) {
        observe(i);
        total = total * 5u32 + i;
    }
    return total;
}

typedef enum Flag [[underlying(i32)]] { FLAG_NONE, FLAG_FIRST = 0x10a, FLAG_LAST = 0x10c } Flag;
global i32 test_number(in i32 number);
global i32 test_name(in Flag name);

// Three tests keep no more than their loop, whether the callee names its
// parameter's type or takes a number.
global i32 number_flags(void) {
    i32 found = 0;
    for (i32 i = 0; i < 3; i++)
        if (test_number(FLAG_FIRST + i)) found |= 1 << i;
    return found;
}

global i32 name_flags(void) {
    i32 found = 0;
    for (i32 i = 0; i < 3; i++)
        if (test_name(FLAG_FIRST + i)) found |= 1 << i;
    return found;
}

#include "peel_exit_values.xh"
