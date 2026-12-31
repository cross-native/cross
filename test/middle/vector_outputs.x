// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef ORDERED_TERMS
#define ORDERED_TERMS 17u32
#endif

static f32 columns[ORDERED_TERMS * 40];
static f32 scales[ORDERED_TERMS];
static f32 results[40];
static i16 signal[136];
static i16 weights[16];
static i32 filtered[40];
static i32 extended_results[120];
static volatile u32 lengths[6] = {0, 1, 4, 8, 37, 39};
union float_image { f32 value; u32 bits; };

[[noinline]] global void ordered_columns(in u32 n) {
    if (n > 40u32) return;
    for (u32 i = 0; i < n; ++i) {
        f32 sum = -0.0f32;
        for (u32 j = 0; j < ORDERED_TERMS; ++j)
            sum += scales[j] * columns[j * 40u32 + i];
        results[i] = sum;
    }
}

[[noinline]] global void grouped_columns() {
    for (u32 i = 0; i < 24u32; ++i) {
        f32 sum = -0.0f32;
        for (u32 j = 0; j < ORDERED_TERMS; ++j)
            sum += scales[j] * columns[j * 40u32 + i];
        results[i] = sum;
    }
}

[[noinline]] global void bounded_products(in u32 n) {
    if (n > 40u32) return;
    for (u32 i = 0; i < n; ++i) {
        i32 sum = 123;
        for (u32 j = 0; j < 8u32; ++j)
            sum -= (i32)signal[i + j] * (i32)signal[i + j + 2u32];
        filtered[i] = sum;
    }
}

[[noinline]] global void extended_windows() {
    for (u32 i = 0; i < 120u32; ++i) {
        i32 sum = 2;
        for (u32 j = 0; j < 16u32; ++j) sum += (i32)signal[i + j] * (i32)weights[j];
        extended_results[i] = sum;
    }
}

[[noinline]] global void signed_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 16u32; ++j)
            sum += (i32)signal[i + j] * (i32)weights[j];
        filtered[i] = sum / 32768;
    }
}

[[noinline]] global void small_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j)
            sum += (i32)signal[i + j] * (i32)weights[j];
        filtered[i] = sum / 8;
    }
}

[[noinline]] global void adjacent_products() {
    for (u32 i = 0; i < 39u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j)
            sum += (i32)signal[i + j] * (i32)signal[i + j + 1u32];
        filtered[i] = sum;
    }
}

[[noinline]] global void subtract_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        i32 sum = 123;
        for (u32 j = 0; j < 3u32; ++j) sum -= (i32)signal[i + j] * (i32)weights[j];
        filtered[i] = sum;
    }
}

static i32 words[56];
[[noinline]] global void word_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j) sum += words[i + j] * words[j];
        filtered[i] = sum / 8;
    }
}

static i64 wide_sums[40];
[[noinline]] global void wide_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        i64 sum = 17i64;
        for (u32 j = 0; j < 3u32; ++j) sum += (i64)words[i + j] * (i64)words[j];
        wide_sums[i] = sum;
    }
}

static u16 magnitudes[56];
static u32 totals[40];
[[noinline]] global void bounded_unsigned_products(in u32 n) {
    if (n > 40u32) return;
    for (u32 i = 0; i < n; ++i) {
        u32 sum = 123u32;
        for (u32 j = 0; j < 3u32; ++j)
            sum -= (u32)magnitudes[i + j] * (u32)magnitudes[i + j + 2u32];
        totals[i] = sum;
    }
}

[[noinline]] global void mixed_windows() {
    for (u32 i = 0; i < 40u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j) sum += (i32)signal[i + j] * (i32)magnitudes[i + j + 1u32];
        filtered[i] = sum;
    }
}

[[noinline]] global void unsigned_windows() {
    for (u32 i = 0; i < 39u32; ++i) {
        u32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j)
            sum += (u32)magnitudes[i + j] * (u32)magnitudes[j];
        totals[i] = sum;
    }
}

[[noinline]] global void overlapping(in i32 *destination, in const i32 *input) {
    for (u32 i = 0; i < 27u32; ++i) {
        i32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j) sum += input[i + j];
        destination[i] = sum;
    }
}

[[noinline]] global void pointer_windows(in u32 *dst, in const u32 *samples,
                                        in const u32 *taps, in u32 count) {
    for (u32 i = 0; i < count; ++i) {
        u32 sum = 13u32;
        for (u32 j = 0; j < 3u32; ++j) sum += samples[i + j + 1u32] * taps[j + 2u32];
        dst[i] = sum;
    }
}

static i32 check_pointer_windows() {
    u32 actual[96], expected[96];
    const volatile u32 *reference = expected;
    pointer_windows((u32 *)0uptr, (const u32 *)0uptr, (const u32 *)0uptr, lengths[0]);
    // Samples occupy [26,26+n+2), coefficients [65,68). Sweep the
    // destination past each boundary, including exact adjacency.
    for (u32 n = 0; n <= 23u32; ++n) {
        for (u32 dst = 0; dst <= 72u32; ++dst) {
            for (u32 i = 0; i < 96u32; ++i) {
                expected[i] = i * 197u32 + 11u32;
                actual[i] = expected[i];
            }
            pointer_windows(&actual[dst], &actual[25], &actual[63], n);
            for (u32 i = 0; i < n; ++i) {
                u32 sum = 13u32;
                for (u32 j = 0; j < 3u32; ++j)
                    sum += reference[26u32 + i + j] * reference[65u32 + j];
                expected[dst + i] = sum;
            }
            for (u32 i = 0; i < 96u32; ++i)
                if (expected[i] != actual[i]) return 12;
        }
    }
    return 0;
}

// A whole group plus a scalar remainder, with both input ranges guarded.
[[noinline]] global void guarded_columns(in f32 *dst, in f32 *values, in f32 *coeff) {
    for (u32 i = 0; i < 25u32; ++i) {
        f32 sum = -0.0f32;
        for (u32 j = 0; j < 3u32; ++j) sum += values[i + j] * coeff[j];
        dst[i] = sum;
    }
}

static i32 check_guarded_columns() {
    f32 actual[100], expected[100];
    const volatile f32 *reference = expected;
    for (u32 dst = 0; dst <= 75u32; ++dst) {
        for (u32 i = 0; i < 100u32; ++i) {
            expected[i] = (f32)((i32)(i % 11u32) - 5) * 0.25f32;
            actual[i] = expected[i];
        }
        guarded_columns(&actual[dst], &actual[25], &actual[65]);
        for (u32 i = 0; i < 25u32; ++i) {
            f32 sum = -0.0f32;
            for (u32 j = 0; j < 3u32; ++j) sum += reference[25u32 + i + j] * reference[65u32 + j];
            expected[dst + i] = sum;
        }
        for (u32 i = 0; i < 100u32; ++i) {
            union float_image result, want;
            result.value = actual[i];
            want.value = expected[i];
            if (result.bits != want.bits) return 19;
        }
    }
    return 0;
}

// Each volatile read precedes the nest and stays live to the final sum.
static volatile f32 registers[40];
#define HELD(OP) OP(0) OP(1) OP(2) OP(3) OP(4) OP(5) OP(6) OP(7) OP(8) OP(9) \
    OP(10) OP(11) OP(12) OP(13) OP(14) OP(15) OP(16) OP(17) OP(18) OP(19) \
    OP(20) OP(21) OP(22) OP(23) OP(24) OP(25) OP(26) OP(27) OP(28) OP(29) \
    OP(30) OP(31) OP(32) OP(33) OP(34) OP(35) OP(36) OP(37) OP(38) OP(39)
#define SAVE(N) f32 held##N = registers[N];
#define SUM(N) + held##N
[[noinline]] global f32 crowded_columns() {
    HELD(SAVE)
    for (u32 i = 0; i < 40u32; ++i) {
        f32 sum = -0.0f32;
        for (u32 j = 0; j < ORDERED_TERMS; ++j)
            sum += scales[j] * columns[j * 40u32 + i];
        results[i] = sum;
    }
    return 0.0f32 HELD(SUM);
}

typedef i64 Row[23];

[[noinline, runtime_only]] global void row_products(i64 *outp, const Row *table, const i64 *coeff) {
    for (i32 j = 0; j < 21; ++j) {
        outp[j] = 5;
        for (i32 k = 0; k < 20; ++k)
            outp[j] += coeff[k] * table[k][j];
    }
}

static Row cells[20];
static i64 factors[20];
static i64 sums[23];

[[noinline]] global void scalar_pair() {
    for (i32 j = 0; j < 21; ++j) {
        sums[j] = 5;
        for (i32 k = 0; k < 20; ++k)
            sums[j] += factors[k] * cells[k][j];
    }
}

[[noinline]] global void single_column() {
    for (i32 j = 0; j < 1; ++j) {
        sums[j] = 3;
        for (i32 k = 0; k < 20; ++k)
            sums[j] += factors[k] * cells[k][j];
    }
}

static i32 check_rows() {
    for (i32 k = 0; k < 20; ++k) {
        factors[k] = (k & 1) ? -1 : 1;
        for (i32 j = 0; j < 23; ++j) cells[k][j] = j * (k + 1) + 2;
    }
    sums[1] = 117;
    single_column();
    if (sums[0] != 3 || sums[1] != 117) return 27;
    sums[21] = 117;
    scalar_pair();
    for (i32 j = 0; j < 21; ++j)
        if (sums[j] != 5 - 10 * j) return 21;
    if (sums[21] != 117) return 22;
    row_products(sums, cells, factors);
    for (i32 j = 0; j < 21; ++j)
        if (sums[j] != 5 - 10 * j) return 23;
    if (sums[21] != 117) return 24;
    // A result supplies the following column's input on the last row.
    row_products(cells[19] + 1, cells, factors);
    i64 last = 2;
    for (i32 j = 0; j < 21; ++j) {
        last = 5 - 10 * j + (20 * j + 2) - last;
        if (cells[19][j + 1] != last) return 25;
    }
    // The seed overwrites an input before any product reads it.
    row_products(cells[0], cells, factors);
    if (cells[0][0] != 8) return 26;
    return 0;
}

global i32 test_main() {
    const i32 rows = check_rows();
    if (rows != 0) return rows;
    for (u32 j = 0; j < ORDERED_TERMS; ++j) {
        scales[j] = j % 2u32 == 0u32 ? -1.0f32 : 1.0f32;
        for (u32 i = 0; i < 40u32; ++i) {
            columns[j * 40u32 + i] = j % 3u32 == 0u32 ? 16777216.0f32 :
                j % 3u32 == 1u32 ? (f32)(i % 5u32) : -16777216.0f32;
        }
    }
    const volatile f32 *a = scales;
    const volatile f32 *b = columns;
    for (u32 c = 0; c < 6u32; ++c) {
        u32 n = lengths[c];
        for (u32 i = 0; i < 40u32; ++i) results[i] = -99.0f32;
        ordered_columns(n);
        for (u32 i = 0; i < 40u32; ++i) {
            f32 sum = -0.0f32;
            for (u32 j = 0; j < ORDERED_TERMS; ++j) sum += a[j] * b[j * 40u32 + i];
            union float_image expected, actual;
            expected.value = i < n ? sum : -99.0f32;
            actual.value = results[i];
            if (actual.bits != expected.bits) return 1;
        }
    }
    for (u32 i = 0; i < 40u32; ++i) results[i] = -91.0f32;
    grouped_columns();
    for (u32 i = 0; i < 40u32; ++i) {
        f32 sum = -0.0f32;
        for (u32 j = 0; j < ORDERED_TERMS; ++j) sum += a[j] * b[j * 40u32 + i];
        union float_image expected, actual;
        expected.value = i < 24u32 ? sum : -91.0f32;
        actual.value = results[i];
        if (actual.bits != expected.bits) return 14;
    }
    // Separately rounded, (1+2^-23)*(1-2^-23) rounds to 1. Fusing
    // the addition to -1 instead leaves a nonzero result.
    union float_image above, below;
    above.bits = 0x3f800001u32;
    below.bits = 0x3f7ffffeu32;
    for (u32 j = 0; j < ORDERED_TERMS; ++j) {
        scales[j] = j == 0u32 ? -1.0f32 : j == 1u32 ? above.value : 0.0f32;
        for (u32 i = 0; i < 40u32; ++i) columns[j * 40u32 + i] = j == 1u32 ? below.value : 1.0f32;
    }
    ordered_columns(37u32);
    for (u32 i = 0; i < 37u32; ++i) {
        union float_image actual;
        actual.value = results[i];
        if (actual.bits != 0u32) return 10;
    }
    grouped_columns();
    for (u32 i = 0; i < 24u32; ++i) {
        union float_image actual;
        actual.value = results[i];
        if (actual.bits != 0u32) return 16;
    }
    for (u32 j = 0; j < ORDERED_TERMS; ++j) {
        scales[j] = 1.0f32;
        for (u32 i = 0; i < 40u32; ++i) columns[j * 40u32 + i] = i % 2u32 == 0 ? -0.0f32 : 0.0f32;
    }
    grouped_columns();
    for (u32 i = 0; i < 24u32; ++i) {
        union float_image actual;
        actual.value = results[i];
        if (actual.bits != (i % 2u32 == 0 ? 0x80000000u32 : 0u32)) return 21;
    }
    for (u32 i = 0; i < 40u32; ++i) registers[i] = (f32)i;
    if (crowded_columns() != 780.0f32) return 5;
    for (u32 i = 0; i < 136u32; ++i) signal[i] = (i16)(i * 1193u32 + 29619u32);
    signal[0] = -32768;
    signal[1] = -32768;
    for (u32 i = 0; i < 16u32; ++i) weights[i] = i % 3u32 == 0u32 ? -30001 : 30003;
    weights[0] = -32768;
    const volatile i16 *s = signal;
    const volatile i16 *w = weights;
    signal[4] = -32768;
    signal[5] = 32767;
    signal[7] = -32768;
    for (u32 n = 0; n <= 40u32; ++n) {
        for (u32 i = 0; i < 40u32; ++i) filtered[i] = -1234;
        bounded_products(n);
        for (u32 i = 0; i < 40u32; ++i) {
            u32 want = 123;
            for (u32 j = 0; j < 8u32; ++j)
                want -= (u32)((i32)s[i + j] * (i32)s[i + j + 2u32]);
            if (filtered[i] != (i < n ? (i32)want : -1234)) return 15;
        }
    }
    extended_windows();
    for (u32 i = 0; i < 120u32; ++i) {
        u32 sum = 2;
        for (u32 j = 0; j < 16u32; ++j) sum += (u32)((i32)s[i + j] * (i32)w[j]);
        if (extended_results[i] != (i32)sum) return 17;
    }
    filtered[39] = -57;
    for (u32 mode = 0; mode < 2u32; ++mode) {
        if (mode == 0u32) signed_windows(); else small_windows();
        for (u32 i = 0; i < 39u32; ++i) {
            u32 sum = 0;
            for (u32 j = 0; j < (mode == 0u32 ? 16u32 : 3u32); ++j)
                sum += (u32)((i32)s[i + j] * (i32)w[j]);
            if (filtered[i] != (i32)sum / (mode == 0u32 ? 32768 : 8)) return 2;
        }
    }
    if (filtered[39] != -57) return 3;
    adjacent_products();
    for (u32 i = 0; i < 39u32; ++i) {
        u32 expected = 0;
        for (u32 j = 0; j < 3u32; ++j)
            expected += (u32)((i32)s[i + j] * (i32)s[i + j + 1u32]);
        if (filtered[i] != (i32)expected) return 13;
    }
    subtract_windows();
    for (u32 i = 0; i < 39u32; ++i) {
        u32 expected = 123u32;
        for (u32 j = 0; j < 3u32; ++j) expected -= (u32)((i32)s[i + j] * (i32)w[j]);
        if (filtered[i] != (i32)expected) return 8;
    }
    for (u32 i = 0; i < 56u32; ++i) magnitudes[i] = (u16)(i * 1193u32 + 43001u32);
    magnitudes[0] = 65535u16;
    magnitudes[5] = 65535u16;
    magnitudes[7] = 32768u16;
    for (u32 i = 0; i < 56u32; ++i) words[i] = (i32)(i * 119039u32 - 32017u32);
    word_windows();
    const volatile i32 *word = words;
    for (u32 i = 0; i < 39u32; ++i) {
        u32 expected = 0;
        for (u32 j = 0; j < 3u32; ++j) expected += (u32)word[i + j] * (u32)word[j];
        if (filtered[i] != (i32)expected / 8) return 7;
    }
    wide_windows();
    for (u32 i = 0; i < 39u32; ++i) {
        i64 expected = 17i64;
        for (u32 j = 0; j < 3u32; ++j) expected += (i64)word[i + j] * (i64)word[j];
        if (wide_sums[i] != expected) return 11;
    }
    unsigned_windows();
    const volatile u16 *m = magnitudes;
    for (u32 i = 0; i < 39u32; ++i) {
        u32 expected = 0;
        for (u32 j = 0; j < 3u32; ++j) expected += (u32)m[i + j] * (u32)m[j];
        if (totals[i] != expected) return 6;
    }
    for (u32 n = 0; n <= 40u32; ++n) {
        for (u32 i = 0; i < 40u32; ++i) totals[i] = 0xfaceu32;
        bounded_unsigned_products(n);
        for (u32 i = 0; i < 40u32; ++i) {
            u32 want = 123u32;
            for (u32 j = 0; j < 3u32; ++j) want -= (u32)m[i + j] * (u32)m[i + j + 2u32];
            if (totals[i] != (i < n ? want : 0xfaceu32)) return 18;
        }
    }
    mixed_windows();
    for (u32 i = 0; i < 40u32; ++i) {
        u32 sum = 0;
        for (u32 j = 0; j < 3u32; ++j) sum += (u32)((i32)s[i + j] * (i32)m[i + j + 1u32]);
        if (filtered[i] != (i32)sum) return 20;
    }
    i32 reference[32];
    for (i32 i = 0; i < 32; ++i) { reference[i] = i - 4; filtered[i] = i - 4; }
    overlapping(&filtered[1], filtered);
    for (i32 i = 0; i < 27; ++i) reference[i + 1] = reference[i] + reference[i + 1] + reference[i + 2];
    for (i32 i = 0; i < 32; ++i) if (filtered[i] != reference[i]) return 4;
    const i32 guard = check_guarded_columns();
    if (guard != 0) return guard;
    return check_pointer_windows();
}
