// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops whose trip count is a known constant compute the same results when
// they are completely peeled: top-, middle-, and bottom-tested loops,
// wrapping and descending counters, recurrences other than counters, values
// read after the loop, branches, calls, and volatile accesses in the body,
// nested and triangular loops, loops over constant tables, whose entries
// fold in each copy, next to writable ones, whose loads stay, floating
// bodies, loops with several exits, and loops left in place because they make
// more passes than -fpeel-times allows, or have copies that would keep too
// many operations.
// Searches whose exit test reads memory are peeled to the extent of the
// array they index, also where they leave into another loop, with each pass
// keeping its test, and keep their results when the inputs stop them at any
// pass, the last one included. test_entry
// returns zero when every result matches; its reference loops run to bounds
// that are not constant, and AArch64 calls it through test_main. It runs
// with -fno-eval-calls, so that the calls run.
// Loops whose exit test the bounds of their recurrences decide are peeled
// to those bounds, each pass keeping its test, and keep their results for
// every number of passes up to the bound, at the bound included; a loop
// that its bounds stop only after more passes than -fpeel-times allows
// stays a loop.

global u32 table[8];
global f32 matrix[16];
global f32 vertex[4][4];
global volatile u32 device;
global u32 calls;

union view { f32 value; u32 bits; };

[[noinline]] global u32 opaque(in u32 value) { return value; }

static u32 bits_of(in f32 value) {
    union view view;
    view.value = value;
    return view.bits;
}
[[noinline]] global void note(in u32 value) { calls = calls * 3u32 + value; }

[[noinline]] global u32 counted(in u32 base) {
    u32 total = base;
    u32 i = 0u32;
    for (; i < 5u32; ++i) {
        total = total * 7u32 + table[i] + i;
    }
    return total + i * 1000u32;
}

[[noinline]] global i32 descending(in i32 base) {
    i32 total = base;
    for (i32 i = 9; i >= 0; i -= 2) {
        total = total * 3 - i;
    }
    return total;
}

[[noinline]] global u32 wrapping(in u32 base) {
    u32 total = base;
    u8 i = 250u8;
    while (i != 4u8) {
        total = total * 5u32 + (u32)i;
        ++i;
    }
    return total ^ (u32)i;
}

[[noinline]] global u32 bottom_tested(in u32 base) {
    u32 total = base;
    u32 i = 0u32;
    u32 last = 0u32;
    do {
        last = total * 2u32 + i;
        total = total + last;
        ++i;
    } while (i < 3u32);
    return total + last * 100u32 + i;
}

[[noinline]] global u32 middle_tested(in u32 base) {
    u32 total = base;
    u32 i = 0u32;
    for (;;) {
        total = total * 11u32 + i;
        if (i == 3u32) break;
        total = total ^ (i << 4);
        ++i;
    }
    return total + i;
}

[[noinline]] global u32 empty(in u32 base) {
    u32 total = base;
    for (u32 i = 4u32; i < 4u32; ++i) total = total * 9u32;
    for (u32 i = 0u32; i < 1u32; ++i) total = total + 77u32;
    return total;
}

[[noinline]] global u32 tripling(in u32 base) {
    u32 total = base;
    u32 x = 1u32;
    while (x < 100u32) {
        total = total + x * base;
        x = x * 3u32;
    }
    return total + x;
}

[[noinline]] global u32 swapping(in u32 a, in u32 b) {
    for (u32 i = 0u32; i < 5u32; ++i) {
        const u32 t = a;
        a = b + i;
        b = t;
    }
    return a * 100u32 + b;
}

[[noinline]] global u32 branching(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 6u32; ++i) {
        if ((i & 1u32) != 0u32) {
            total = total * 3u32 + table[i];
        } else if (table[i] > 4u32) {
            total = total - i;
        } else {
            total = total + 1u32;
        }
    }
    return total;
}

[[noinline]] global u32 effects(in u32 base) {
    calls = base;
    for (u32 i = 0u32; i < 4u32; ++i) {
        device = i;
        note(i + device);
    }
    return calls;
}

[[noinline]] global u32 nested(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 3u32; ++i) {
        for (u32 j = 0u32; j < i; ++j) {
            total = total * 13u32 + i * 4u32 + j;
        }
        for (u32 j = 0u32; j < 2u32; ++j) {
            total = total + table[i + j];
        }
    }
    return total;
}

[[noinline]] global u32 second_exit(in u32 limit) {
    u32 total = 0u32;
    for (u32 i = 0u32; i < 6u32; ++i) {
        if (table[i] > limit) break;
        total = total + table[i];
    }
    return total;
}

[[noinline]] global u32 long_loop(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 5000u32; ++i) total = total * 3u32 + i;
    return total;
}

// The matrix entries stored before the loop are the values its peeled
// passes read.
[[noinline]] global u32 transform(in u32 count) {
    matrix[0] = 0.5f32;
    matrix[1] = 2.0f32;
    matrix[2] = -1.0f32;
    matrix[3] = 3.0f32;
    matrix[4] = 1.0f32;
    matrix[5] = 0.25f32;
    matrix[6] = 4.0f32;
    matrix[7] = -2.0f32;
    for (u32 k = 0u32; k < 4u32; ++k) {
        for (u32 c = 0u32; c < 4u32; ++c) vertex[k][c] = (f32)(k * 4u32 + c);
    }
    for (u32 n = 0u32; n < count; ++n) {
        const u32 k = n & 3u32;
        const f32 x = vertex[k][0];
        const f32 y = vertex[k][1];
        const f32 z = vertex[k][2];
        const f32 w = vertex[k][3];
        for (u32 row = 0u32; row < 2u32; ++row) {
            vertex[k][row] = matrix[row * 4u32] * x + matrix[row * 4u32 + 1u32] * y +
                             matrix[row * 4u32 + 2u32] * z +
                             matrix[row * 4u32 + 3u32] * w;
        }
    }
    u32 sum = 0u32;
    for (u32 k = 0u32; k < 4u32; ++k) {
        for (u32 c = 0u32; c < 4u32; ++c) sum = sum * 31u32 + bits_of(vertex[k][c]);
    }
    return sum;
}

static const u16 primes[8] = {2u16, 3u16, 5u16, 7u16, 11u16, 13u16, 17u16, 19u16};

// A loop over a constant table: in each copy the index and the entry are
// constants.
[[noinline]] global u32 prime_weights(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 8u32; ++i) {
        total = total * 3u32 + (u32)primes[i] * (i + 1u32);
    }
    return total;
}

// Each copy keeps its load from the writable table and folds the constant
// one.
[[noinline]] global u32 scaled(in u32 base) {
    u32 total = base;
    for (u32 i = 0u32; i < 8u32; ++i) total = total + table[i] * (u32)primes[7u32 - i];
    return total;
}

// A recurrence that the exit test does not read, with a constant start, is
// constant in each copy too.
[[noinline]] global u32 hopping(in u32 base) {
    u32 total = base;
    u32 j = 3u32;
    for (u32 i = 0u32; i < 6u32; ++i) {
        total = total * 5u32 + table[j];
        j = (j + 3u32) & 7u32;
    }
    return total + j * 100u32;
}

// Its copies would keep a load, an exclusive or, a multiplication, and an
// addition for each of 64 passes, more than the presets allow.
[[noinline]] global u32 mixing(in u32 factor) {
    u32 total = 1u32;
    for (u32 i = 0u32; i < 64u32; ++i) total = (total ^ table[i & 7u32]) * factor + i;
    return total;
}

// Seventeen passes, one more than the default -fpeel-times allows.
[[noinline]] global u32 seventeen(in u32 factor) {
    u32 total = 1u32;
    for (u32 i = 0u32; i < 17u32; ++i) total = (total ^ table[i & 7u32]) * factor + i;
    return total;
}

// The corners of a square from a constant table through a 3x4 matrix: the
// table entries fold in each copy, the floating operations stay.
static const f32 square[4][3] = {
    {-8.0f32, -8.0f32, 0.0f32},
    {8.0f32, -8.0f32, 0.0f32},
    {8.0f32, 8.0f32, 0.0f32},
    {-8.0f32, 8.0f32, 0.0f32},
};
global f32 projection[8];
global f32 screen[8];

[[noinline]] global u32 corners(in const f32 *m, in f32 *points) {
    u32 visible = 0u32;
    for (u32 v = 0u32; v < 4u32; ++v) {
        const f32 x = square[v][0];
        const f32 y = square[v][1];
        const f32 z = square[v][2];
        const f32 cx = m[0] * x + m[1] * y + m[2] * z + m[3];
        const f32 cy = m[4] * x + m[5] * y + m[6] * z + m[7];
        points[2u32 * v] = cx;
        points[2u32 * v + 1u32] = cy;
        if (cx >= 0.0f32 && cx < 320.0f32) visible = visible + 1u32;
    }
    return visible;
}

// Projects with the matrix `m`; zero when the visible count and the screen
// coordinates are the expected ones, which exact arithmetic gives.
static u32 projects(in f32 m0, in f32 m1, in f32 m2, in f32 m3, in f32 m4,
                     in f32 m5, in f32 m6, in f32 m7, in u32 visible,
                     in const f32 *expected) {
    projection[0] = m0;
    projection[1] = m1;
    projection[2] = m2;
    projection[3] = m3;
    projection[4] = m4;
    projection[5] = m5;
    projection[6] = m6;
    projection[7] = m7;
    if ($::runtime(corners(&projection[0], &screen[0])) != visible) return 1u32;
    for (u32 k = 0u32; k < opaque(8u32); ++k) {
        if (screen[k] != expected[k]) return 1u32;
    }
    return 0u32;
}

global u32 slots[8];
global u16 halves[5];
global i32 odd[8];

global u32 peel_values[8];
global u32 peel_factors[2];
global u32 peel_other;
static const u16 peel_salts[8] = {3u16, 2u16, 7u16, 5u16, 4u16, 6u16, 9u16, 8u16};

// Each continuing copy reads one of two unmodified locations. The source
// index also decides the salt and which copy makes the store.
[[noinline]] global u32 repeated_extent(in u32 hash) {
    u32 i = 0u32;
    u32 value;
    do {
        value = peel_values[i];
        hash = ((hash ^ peel_factors[i & 1u32]) * value) + (u32)peel_salts[i];
        if (i == 0u32) peel_other = hash;
        ++i;
    } while (value != 0u32);
    return hash;
}

// The first copy stores an entry which only the later copies read.
[[noinline]] global u32 aliased_extent(in u32 hash) {
    u32 i = 0u32;
    u32 value;
    do {
        value = peel_values[i];
        hash = ((hash ^ peel_factors[i & 1u32]) * value) + (u32)peel_salts[i];
        if (i == 0u32) peel_factors[1] = hash;
        ++i;
    } while (value != 0u32);
    return hash;
}

// The unsigned low half is a signed view, then sign-extends before the
// integer-to-floating conversion. The high half does not affect the sum.
[[noinline]] global f32 casting_extent(in f32 total) {
    u32 i = 0u32;
    u32 value;
    do {
        value = peel_values[i];
        total = total + (f32)(i32)(i16)(u16)value;
        ++i;
    } while (value != 0u32);
    return total;
}

static u32 check_extent_prices() {
    for (u32 stop = 0u32; stop < opaque(8u32); ++stop) {
        peel_factors[0] = 17u32;
        peel_factors[1] = 41u32;
        u32 repeated = 11u32;
        u32 aliased = repeated;
        u32 odd_factor = 41u32;
        i32 total = 6;
        for (u32 i = 0u32; i <= stop; ++i) {
            const u32 value = i == stop ? 0u32 : 0x17248000u32 + i * 4097u32;
            peel_values[i] = value;
            const u32 factor = (i & 1u32) != 0u32 ? 41u32 : 17u32;
            const u32 alias_factor = (i & 1u32) != 0u32 ? odd_factor : 17u32;
            repeated = (repeated ^ factor) * value + (u32)peel_salts[i];
            aliased = (aliased ^ alias_factor) * value + (u32)peel_salts[i];
            if (i == 0u32) odd_factor = aliased;
            if (i != stop) total += (i32)(i * 4097u32) - 32768;
        }
        if ($::runtime(repeated_extent(11u32)) != repeated || peel_factors[1] != 41u32)
            return 36u32;
        if ($::runtime(aliased_extent(11u32)) != aliased || peel_factors[1] != odd_factor)
            return 37u32;
        if ($::runtime(casting_extent(6.0f32)) != (f32)total) return 38u32;
    }
    return 0u32;
}

// Searches whose exit test reads the array they index make at most as many
// passes as keep the access inside it: completely peeled, each pass keeps
// its test. The word, its index, and its address leave the loop.
[[noinline]] global u32 first_free(in u32 full) {
    u32 w = 0u32;
    while (slots[w] == full) ++w;
    const u32 word = slots[w];
    slots[w] = word | 1u32;
    return w * 1000u32 + word;
}

// Tested after the access, at the bottom: the last pass leaves after it.
[[noinline]] global u32 summed_to_zero() {
    u32 i = 0u32;
    u32 total = 0u32;
    u16 value;
    do {
        value = halves[i];
        total = total * 3u32 + (u32)value;
        ++i;
    } while (value != 0u16);
    return total * 16u32 + i;
}

// A descending index leaves the array below its first element.
[[noinline]] global u32 last_used() {
    u32 i = 7u32;
    while (slots[i] == 0u32) --i;
    return i;
}

// A signed index stepping by two, into an automatic array.
[[noinline]] global i32 odd_match(in i32 key) {
    i32 local[8];
    for (i32 k = 0; k < 8; ++k) local[k] = odd[k];
    i32 i = 1;
    while (local[i] != key) i += 2;
    return i;
}

// A call before the access may end the pass, so the access bounds nothing.
[[noinline]] global u32 noted_search(in u32 full) {
    u32 w = 0u32;
    for (;;) {
        note(w);
        if (slots[w] != full) break;
        ++w;
    }
    return w;
}

// Digits written until the quotient is zero, bounded by the extent of
// `digits`, whose loop leaves into the padding loop's header: that header is
// no block of the digit loop alone, so the exit edge gets one of its own.
// padded_reference writes through a pointer, whose extent bounds nothing.
[[noinline]] global u32 padded_digits(in u32 value, in u32 width) {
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

[[noinline]] global u32 padded_reference(in u8 *digits, in u32 value,
                                         in u32 width) {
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

global u8 reference_digits[10];

// Copies of a peeled loop read what earlier copies or the code before the
// loop stored. In `forwarded_product`, every copy multiplies a view entry by
// the stored zeros and one of `forwarded_model`, and the equal products
// merge. In `forwarded_transform`, a view stored before the loop, a model
// that each pass places, and their product, which four vertices read,
// forward from their stores in every pass. The references run their loops
// to bounds that are not constant.
global f32 forwarded_view[4];
global f32 forwarded_model[4];
global f32 forwarded_products[16];
global f32 reference_products[16];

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

[[noinline]] global f32 forwarded_transform_reference(in f32 c, in f32 s,
                                                      in f32 tx, in f32 ty,
                                                      in u32 passes) {
    return forwarded_project(c, s, tx, ty, passes, opaque(4u32));
}

static u8 decimal[12];
static u8 reference[12];

// Below 60: at most two digits.
[[noinline]] global u32 minute_digits(in u32 t) {
    u32 value = (t / 60u32) % 60u32;
    u32 count = 0u32;
    do {
        decimal[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    return count;
}

// Below 256, tested at the top: at most three passes, the last test only.
[[noinline]] global u32 byte_digits(in u32 n) {
    u32 value = n & 255u32;
    u32 count = 0u32;
    while (value >= 10u32) {
        decimal[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    }
    decimal[count] = (u8)('0' + value);
    return count + 1u32;
}

// Any u32: at most ten digits.
[[noinline]] global u32 word_digits(in u32 value) {
    u32 count = 0u32;
    do {
        decimal[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    return count;
}

// Between -999 and 999: at most three digits, of either sign.
[[noinline]] global u32 signed_digits(in i32 v) {
    i32 value = v % 1000;
    u32 count = 0u32;
    do {
        const i32 digit = value % 10;
        decimal[count] = (u8)('0' + (digit < 0 ? -digit : digit));
        value = value / 10;
        ++count;
    } while (value != 0);
    return count;
}

// Halving a value below 65536 to one: at most sixteen passes.
[[noinline]] global u32 halvings(in u32 n) {
    u32 value = n & 0xffffu32;
    u32 count = 0u32;
    while (value > 1u32) {
        value = value >> 1u32;
        count = count * 3u32 + value;
    }
    return count;
}

// Counting a byte down to zero takes up to 255 passes: it stays a loop.
[[noinline]] global u32 count_down(in u32 n) {
    u32 value = n & 255u32;
    u32 total = 0u32;
    while (value != 0u32) {
        value = value - 1u32;
        total = total * 3u32 + value;
    }
    return total;
}

// The digits of VALUE in `reference` through a divisor that is not
// constant, and how many there are.
static u32 count_reference_digits(in u32 value) {
    const u32 ten = opaque(10u32);
    u32 count = 0u32;
    do {
        reference[count] = (u8)('0' + value % ten);
        value = value / ten;
        ++count;
    } while (value != 0u32);
    return count;
}

static u32 same_digits(in u32 count) {
    for (u32 k = 0u32; k < count; ++k) {
        if (decimal[k] != reference[k]) return 0u32;
    }
    return 1u32;
}

static u32 check_tag_exits();

static u32 check_bounded() {
    const u32 minutes[5] = {0u32, 9u32, 10u32, 45u32, 59u32};
    for (u32 k = 0u32; k < opaque(5u32); ++k) {
        const u32 t = (opaque(7u32) * 60u32 + minutes[k]) * 60u32 + opaque(59u32);
        const u32 count = count_reference_digits(minutes[k]);
        if ($::runtime(minute_digits(t)) != count || same_digits(count) == 0u32) {
            return 30u32;
        }
    }
    const u32 bytes[7] = {0u32, 9u32, 10u32, 99u32, 100u32, 255u32, 0x1ffu32};
    for (u32 k = 0u32; k < opaque(7u32); ++k) {
        const u32 count = count_reference_digits(bytes[k] & 255u32);
        if ($::runtime(byte_digits(bytes[k])) != count || same_digits(count) == 0u32) {
            return 31u32;
        }
    }
    u32 power = 1u32;
    for (u32 digits = 1u32; digits <= opaque(10u32); ++digits) {
        const u32 low = digits == 1u32 ? 0u32 : power;
        const u32 high = digits == 10u32 ? 0xffffffffu32 : power * 10u32 - 1u32;
        for (u32 value = low; ; value = high) {
            const u32 count = count_reference_digits(value);
            if (count != digits || $::runtime(word_digits(value)) != count ||
                same_digits(count) == 0u32) {
                return 32u32;
            }
            if (value == high) break;
        }
        power = power * 10u32;
    }
    const i32 signs[12] = {-999, -100, -99, -10, -9, -1, 0, 1, 9, 10, 999, 1999};
    for (u32 k = 0u32; k < opaque(12u32); ++k) {
        const i32 value = signs[k] % 1000;
        const u32 count = count_reference_digits((u32)(value < 0 ? -value : value));
        if ($::runtime(signed_digits(signs[k])) != count || same_digits(count) == 0u32) {
            return 33u32;
        }
    }
    const u32 halves_of[6] = {0u32, 1u32, 2u32, 3u32, 0x8000u32, 0x1ffffu32};
    for (u32 k = 0u32; k < opaque(6u32); ++k) {
        u32 value = halves_of[k] & opaque(0xffffu32);
        u32 count = 0u32;
        while (value > opaque(1u32)) {
            value = value >> 1u32;
            count = count * 3u32 + value;
        }
        if ($::runtime(halvings(halves_of[k])) != count) return 34u32;
    }
    for (u32 k = 0u32; k < opaque(6u32); ++k) {
        u32 value = bytes[k] & opaque(255u32);
        u32 total = 0u32;
        while (value != 0u32) {
            value = value - 1u32;
            total = total * 3u32 + value;
        }
        if ($::runtime(count_down(bytes[k])) != total) return 35u32;
    }
    return check_tag_exits();
}

#include "peel_exit_values.xh"

// The array extent bounds the header visits. On the last visit either the
// zero in the header or the match in the body can end the search.
[[noinline]] static u32 sentinel_match(in u32 wanted) {
    for (u32 i = 0u32; samples[i] != 0u32; ++i) {
        if (samples[i] == wanted) return 11u32 + i;
    }
    return 71u32;
}

[[noinline]] static u32 check_tag_exits() {
    const u32 match[5] = {11u32, 14u32, 69u32, 68u32, 0u32};
    const u32 weighted[5] = {33u32, 35u32, 46u32, 119u32, 0u32};
    for (u32 change = 0u32; change < opaque(2u32); ++change) {
        for (u32 i = 0u32; i < opaque(4u32); ++i) samples[i] = i + change;
        for (u32 stop = 0u32; stop <= opaque(4u32); ++stop) {
            u32 a = 1u32, b = 2u32, c = 3u32, d = 4u32, e = 5u32, f = 6u32;
            for (u32 k = 0u32; k < opaque(4u32); ++k) {
                a += (k + change) * b;
                b ^= a + c;
                c += b * d;
                d ^= c + e;
                e += d * f;
                f ^= e + a;
                if (k == stop) break;
            }
            u32 prefix = 0u32;
            for (u32 k = 0u32; k < opaque(4u32); ++k) {
                prefix += (u32)tags[k];
                if (k == stop) break;
            }
            if ($::runtime(find_sample(stop + change)) != stop) return 38u32;
            u32 raw_tag = stop == 4u32 ? 0u32 : (u32)tags[stop];
            if ($::runtime(read_observed_tag(raw_tag)) != prefix) return 36u32;
            u32 wanted = stop == 4u32 ? 0u32 : (u32)tags[stop] + stop + change;
            if ($::runtime(tag_accumulators(wanted, 1u32, 2u32, 3u32, 4u32, 5u32, 6u32)) !=
                a + b + c + d + e + f) return 35u32;
            for (u32 n = 0u32; n <= opaque(4u32); ++n) {
                u32 i = 0u32;
                u32 sum = 1u32;
                u32 count = 0u32;
                for (; i < n; ++i) {
                    sum = sum * 3u32 + i + change;
                    ++count;
                    if (i == stop) break;
                }
                visits = 0u32;
                if ($::runtime(limited_tag(weighted[stop], n)) != sum + 7u32 * i ||
                    visits != count) return 32u32;
                if (n == 4u32) {
                    if ($::runtime(find_tag(match[stop], 0u32)) != sum + 7u32 * i)
                        return 33u32;
                    u32 weight = i == 4u32 ? 7u32 : 13u32;
                    if ($::runtime(find_tag(0u32, match[stop])) != sum + weight * i)
                        return 34u32;
                }
            }
        }
    }
    for (u32 stop = 0u32; stop < opaque(4u32); ++stop) {
        for (u32 j = 0u32; j < opaque(4u32); ++j) samples[j] = j + 1u32;
        u32 hash = 1u32;
        for (u32 k = 0u32; k < stop; ++k) hash = hash * 3u32 + weighted[k];
        if ($::runtime(weighted_sentinel(stop + 1u32)) != hash * 3u32 + weighted[stop] + stop)
            return 40u32;
        samples[stop] = 0u32;
        if ($::runtime(weighted_sentinel(9u32)) != hash + 71u32) return 41u32;
    }
    for (u32 i = 0u32; i < opaque(4u32); ++i) samples[i] = i + 1u32;
    if ($::runtime(sentinel_match(4u32)) != 14u32) return 36u32;
    samples[3] = 0u32;
    if ($::runtime(sentinel_match(4u32)) != 71u32) return 37u32;
    return 0u32;
}

// The second loop reads a result from the first. The two arms of the
// branch have independent loops and reach a shared exit.
static u32 shifts(u32 x, u32 side) {
    u32 step = 4;
    do { x += step; step >>= 1; } while (step);
    step = 2;
    do { x *= 2; } while (--step);
    if (side) {
        step = 3;
        do { x -= step; } while (--step);
    } else {
        step = 2;
        do { x += step; } while (--step);
    }
    return x;
}

global u32 test_entry() {
    if ($::runtime(shifts(8, 1)) != 54 || $::runtime(shifts(5, 0)) != 51) return 32u32;
    const u32 extent = check_extent_prices();
    if (extent != 0u32) return extent;
    if (check_bounded() != 0u32) return check_bounded();
    for (u32 i = 0u32; i < 8u32; ++i) table[i] = i * i + 1u32;
    u32 expected = 3u32;
    for (u32 i = 0u32; i < opaque(5u32); ++i) {
        expected = expected * 7u32 + table[i] + i;
    }
    if ($::runtime(counted(3u32)) != expected + 5000u32) return 1u32;
    // i = 9, 7, 5, 3, 1.
    if ($::runtime(descending(2)) != ((((2 * 3 - 9) * 3 - 7) * 3 - 5) * 3 - 3) * 3 - 1)
        return 2u32;
    expected = 6u32;
    for (u32 i = 250u32; i != opaque(260u32); ++i) {
        expected = expected * 5u32 + (i & 255u32);
    }
    if ($::runtime(wrapping(6u32)) != (expected ^ 4u32)) return 3u32;
    // total: 4, 12 (last 8), 37 (last 25), 113 (last 76); i = 3.
    if ($::runtime(bottom_tested(4u32)) != 113u32 + 7600u32 + 3u32) return 4u32;
    expected = 2u32;
    for (u32 i = 0u32; i < opaque(4u32); ++i) {
        expected = expected * 11u32 + i;
        if (i != 3u32) expected = expected ^ (i << 4);
    }
    if ($::runtime(middle_tested(2u32)) != expected + 3u32) return 5u32;
    if ($::runtime(empty(5u32)) != 82u32) return 6u32;
    // x = 1, 3, 9, 27, 81, then 243.
    if ($::runtime(tripling(2u32)) != 2u32 + 121u32 * 2u32 + 243u32) return 7u32;
    // (a, b): (1, 2) (2, 1) (2, 2) (4, 2) (5, 4) (8, 5).
    if ($::runtime(swapping(1u32, 2u32)) != 805u32) return 8u32;
    expected = 9u32;
    for (u32 i = 0u32; i < opaque(6u32); ++i) {
        if ((i & 1u32) != 0u32) {
            expected = expected * 3u32 + table[i];
        } else if (table[i] > 4u32) {
            expected = expected - i;
        } else {
            expected = expected + 1u32;
        }
    }
    if ($::runtime(branching(9u32)) != expected) return 9u32;
    device = 0u32;
    // calls: 1, then 3 * 1 + 0, 3 * 3 + 2, 3 * 11 + 4, 3 * 37 + 6.
    if ($::runtime(effects(1u32)) != 117u32 || device != 3u32) return 10u32;
    expected = 3u32;
    for (u32 i = 0u32; i < opaque(3u32); ++i) {
        for (u32 j = 0u32; j < i; ++j) expected = expected * 13u32 + i * 4u32 + j;
        for (u32 j = 0u32; j < opaque(2u32); ++j) expected = expected + table[i + j];
    }
    if ($::runtime(nested(3u32)) != expected) return 11u32;
    // table: 1 2 5 10 17 26.
    if ($::runtime(second_exit(6u32)) != 8u32 ||
        $::runtime(second_exit(100u32)) != 61u32) return 12u32;
    expected = 1u32;
    for (u32 i = 0u32; i < opaque(5000u32); ++i) expected = expected * 3u32 + i;
    if ($::runtime(long_loop(1u32)) != expected) return 13u32;
    // Each pass maps vertex k to (0.5x + 2y - z + 3w, x + 0.25y + 4z - 2w).
    f32 v[4][4];
    for (u32 k = 0u32; k < opaque(4u32); ++k) {
        for (u32 c = 0u32; c < opaque(4u32); ++c) v[k][c] = (f32)(k * 4u32 + c);
    }
    for (u32 n = 0u32; n < opaque(6u32); ++n) {
        const u32 k = n & 3u32;
        const f32 x = v[k][0];
        const f32 y = v[k][1];
        v[k][0] = 0.5f32 * x + 2.0f32 * y + -1.0f32 * v[k][2] + 3.0f32 * v[k][3];
        v[k][1] = 1.0f32 * x + 0.25f32 * y + 4.0f32 * v[k][2] + -2.0f32 * v[k][3];
    }
    expected = 0u32;
    for (u32 k = 0u32; k < opaque(4u32); ++k) {
        for (u32 c = 0u32; c < opaque(4u32); ++c) {
            expected = expected * 31u32 + bits_of(v[k][c]);
        }
    }
    if ($::runtime(transform(6u32)) != expected) return 14u32;
    // The first word other than `full` stops the search at every position.
    for (u32 stop = 0u32; stop < opaque(8u32); ++stop) {
        for (u32 k = 0u32; k < opaque(8u32); ++k) {
            slots[k] = k < stop ? 4294967295u32 : k * 6u32;
        }
        if ($::runtime(first_free(4294967295u32)) != stop * 1000u32 + stop * 6u32 ||
            slots[stop] != (stop * 6u32 | 1u32)) {
            return 15u32;
        }
        if ($::runtime(noted_search(4294967295u32)) != stop) return 16u32;
    }
    // Sums 9, 8, then 0 at index 2; and 1, 2, 3, 4, 0 to the last element.
    halves[0] = 9u16;
    halves[1] = 8u16;
    halves[2] = 0u16;
    if ($::runtime(summed_to_zero()) != ((9u32 * 3u32 + 8u32) * 3u32) * 16u32 + 3u32)
        return 17u32;
    for (u32 k = 0u32; k < opaque(4u32); ++k) halves[k] = (u16)(k + 1u32);
    halves[4] = 0u16;
    expected = 0u32;
    for (u32 k = 0u32; k < opaque(5u32); ++k) {
        expected = expected * 3u32 + (u32)halves[k];
    }
    if ($::runtime(summed_to_zero()) != expected * 16u32 + 5u32) return 18u32;
    for (u32 last = 0u32; last < opaque(8u32); ++last) {
        for (u32 k = 0u32; k < opaque(8u32); ++k) slots[k] = k == last ? 3u32 : 0u32;
        if ($::runtime(last_used()) != last) return 19u32;
    }
    for (i32 k = 0; k < (i32)opaque(8u32); ++k) odd[k] = k * 10;
    if ($::runtime(odd_match(10)) != 1 || $::runtime(odd_match(70)) != 7 ||
        $::runtime(odd_match(50)) != 5) {
        return 20u32;
    }
    for (u32 i = 0u32; i < opaque(8u32); ++i) table[i] = i * i + 1u32;
    expected = 7u32;
    for (u32 i = 0u32; i < opaque(8u32); ++i) {
        expected = expected * 3u32 + (u32)primes[i] * (i + 1u32);
    }
    if ($::runtime(prime_weights(7u32)) != expected) return 21u32;
    expected = 5u32;
    for (u32 i = 0u32; i < opaque(8u32); ++i) {
        expected = expected + table[i] * (u32)primes[7u32 - i];
    }
    if ($::runtime(scaled(5u32)) != expected) return 22u32;
    // j = 3, 6, 1, 4, 7, 2, then 5.
    expected = 2u32;
    u32 hop = 3u32;
    for (u32 i = 0u32; i < opaque(6u32); ++i) {
        expected = expected * 5u32 + table[hop];
        hop = (hop + 3u32) & 7u32;
    }
    if (hop != 5u32 || $::runtime(hopping(2u32)) != expected + 500u32) return 23u32;
    expected = 1u32;
    for (u32 i = 0u32; i < opaque(64u32); ++i) expected = (expected ^ table[i & 7u32]) * 3u32 + i;
    if ($::runtime(mixing(3u32)) != expected) return 24u32;
    expected = 1u32;
    for (u32 i = 0u32; i < opaque(17u32); ++i) expected = (expected ^ table[i & 7u32]) * 5u32 + i;
    if ($::runtime(seventeen(5u32)) != expected) return 28u32;
    // (2x + y / 2 + 3z + 4, -3x / 2 + y + z / 4 + 60) at x, y = -8 and 8.
    const f32 near[8] = {-16.0f32, 64.0f32, 16.0f32, 40.0f32,
                         24.0f32, 56.0f32, -8.0f32, 80.0f32};
    if (projects(2.0f32, 0.5f32, 3.0f32, 4.0f32, -1.5f32, 1.0f32, 0.25f32, 60.0f32, 2u32,
                 &near[0]) != 0u32) {
        return 25u32;
    }
    // 460 is past the right edge.
    const f32 wide[8] = {140.0f32, 7.0f32, 300.0f32, 7.0f32,
                         460.0f32, 7.0f32, 300.0f32, 7.0f32};
    if (projects(10.0f32, 10.0f32, 0.0f32, 300.0f32, 0.0f32, 0.0f32, 1.0f32, 7.0f32, 3u32,
                 &wide[0]) != 0u32) {
        return 26u32;
    }
    // 319 is the last visible column, 320 the first hidden one.
    const f32 edge[8] = {319.0f32, 31.0f32, 320.0f32, -1.0f32,
                         320.0f32, -33.0f32, 319.0f32, -1.0f32};
    if (projects(0.0625f32, 0.0f32, 0.0f32, 319.5f32, -2.0f32, -2.0f32, 0.0f32, -1.0f32,
                 2u32, &edge[0]) != 0u32) {
        return 27u32;
    }
    for (u32 i = 0u32; i < opaque(4u32); ++i) {
        forwarded_view[i] = (f32)i * 1.5f32 - 2.0f32;
    }
    $::runtime(forwarded_product());
    for (u32 i = 0u32; i < opaque(4u32); ++i) {
        for (u32 j = 0u32; j < opaque(4u32); ++j) {
            reference_products[i * 4u32 + j] =
                forwarded_view[i] * (j == 3u32 ? 1.0f32 : 0.0f32);
        }
    }
    for (u32 k = 0u32; k < opaque(16u32); ++k) {
        if (forwarded_products[k] != reference_products[k]) return 30u32;
    }
    if ($::runtime(forwarded_transform(0.8f32, 0.6f32, 1.5f32, -2.0f32, 3u32)) !=
        forwarded_transform_reference(0.8f32, 0.6f32, 1.5f32, -2.0f32, 3u32)) {
        return 31u32;
    }
    // Every digit count, each width up to the extent, and the largest value.
    const u32 values[12] = {0u32, 7u32, 10u32, 99u32, 100u32, 12345u32,
                            999999u32, 1000000u32, 99999999u32,
                            999999999u32, 1000000000u32, 4294967295u32};
    for (u32 i = 0u32; i < opaque(12u32); ++i) {
        for (u32 width = 0u32; width <= opaque(10u32); ++width) {
            if ($::runtime(padded_digits(values[i], width)) !=
                padded_reference(reference_digits, values[i], width)) {
                return 29u32;
            }
        }
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
