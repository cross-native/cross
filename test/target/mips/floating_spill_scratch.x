// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep both banks busy: the floating working set exceeds either FPR palette,
// while the words must survive each floating operation and each loop edge.
#ifndef HAS_TRUNC
#define HAS_TRUNC 1
#endif
#ifndef SINGLE_FLOAT
#define SINGLE_FLOAT 0
#endif
#ifndef FP
#define FP f64
#endif
#ifndef CROSS_ABI
#if WORD64
#define CROSS_ABI "x64"
#else
#define CROSS_ABI "x32"
#endif
#endif
global volatile u32 words[16] = {
    3u32, 5u32, 7u32, 9u32, 11u32, 13u32,
    15u32, 17u32, 19u32, 21u32, 23u32, 25u32,
    27u32, 29u32, 31u32, 33u32};
global volatile FP numbers[36] = {
    (FP)1u32, (FP)2u32, (FP)3u32, (FP)4u32, (FP)5u32, (FP)6u32,
    (FP)7u32, (FP)8u32, (FP)9u32, (FP)10u32, (FP)11u32, (FP)12u32,
    (FP)13u32, (FP)14u32, (FP)15u32, (FP)16u32, (FP)17u32, (FP)18u32,
    (FP)19u32, (FP)20u32, (FP)21u32, (FP)22u32, (FP)23u32, (FP)24u32,
    (FP)25u32, (FP)26u32, (FP)27u32, (FP)28u32, (FP)29u32, (FP)30u32,
    (FP)31u32, (FP)32u32, (FP)33u32, (FP)34u32, (FP)35u32, (FP)36u32};
global volatile FP float_sink;
global volatile FP buffer[36];
global volatile u32 word_sink;
union single_bits { f32 f; u32 u; };
union double_bits { f64 f; u64 u; };

[[abi(CROSS_ABI), noinline, runtime_only]]
global FP float_pair(in FP a, in FP b) {
    float_sink = a;
    return a + b;
}
typedef FP (*float_fn)(in FP a, in FP b) [[abi(CROSS_ABI)]];
[[noinline, runtime_only]]
static float_fn choose_float(in u32 seed) {
    word_sink = seed;
    return float_pair;
}

#define FLOATS(M) \
    M(0) M(1) M(2) M(3) M(4) M(5) \
    M(6) M(7) M(8) M(9) M(10) M(11) \
    M(12) M(13) M(14) M(15) M(16) M(17) \
    M(18) M(19) M(20) M(21) M(22) M(23) \
    M(24) M(25) M(26) M(27) M(28) M(29) \
    M(30) M(31) M(32) M(33) M(34) M(35)
#define WORDS(M) \
    M(0,1) M(1,2) M(2,3) M(3,4) M(4,5) M(5,6) \
    M(6,7) M(7,8) M(8,9) M(9,10) M(10,11) M(11,12) \
    M(12,13) M(13,14) M(14,15) M(15,0)
#define DECL_FLOAT(i) FP q##i = numbers[i];
#define DECL_WORD(i,j) u32 w##i = words[i] + seed * (2u32 * i + 1u32);
#define STEP_WORD(i,j) w##i = (w##i ^ (r + 13u32 * i)) + w##j;
#define SUM_FLOAT(i) + (f64)q##i
#define SUM_WORD(i,j) + (f64)w##i
#define BEGIN_PRESSURE FLOATS(DECL_FLOAT) WORDS(DECL_WORD) u32 r = seed;
#define END_PRESSURE WORDS(STEP_WORD) r ^= w15;
#define CHECKSUM return (f64)r FLOATS(SUM_FLOAT) WORDS(SUM_WORD);

#define PAIRS(M) \
    M(0,1) M(1,2) M(2,3) M(3,4) M(4,5) M(5,6) \
    M(6,7) M(7,8) M(8,9) M(9,10) M(10,11) M(11,12) \
    M(12,13) M(13,14) M(14,15) M(15,16) M(16,17) M(17,18) \
    M(18,19) M(19,20) M(20,21) M(21,22) M(22,23) M(23,24) \
    M(24,25) M(25,26) M(26,27) M(27,28) M(28,29) M(29,30) \
    M(30,31) M(31,32) M(32,33) M(33,34) M(34,35) M(35,0)
#if HAS_TRUNC
#define TRUNCATE(i) r += (u32)q##i + (u32)(i32)q##i;
#else
#define TRUNCATE(i)
#endif
#define OP_ARITHMETIC(i,j) \
        q##i = ((q##i + q##j) * (FP)3u32) / (FP)2u32 - (FP)1u32; \
        r += (u32)(q##i > q##j); \
        q##i = (r & 1u32) != 0u32 ? q##i : q##j; \
        q##j = q##i < q##j ? q##i : q##j;
#define OP_CONVERT(i,j) \
        q##i += (FP)(i32)(r & 31u32) + (FP)(r & 63u32); \
        q##i = (FP)(f32)(f64)q##i; \
        TRUNCATE(i) \
        q##j += (FP)(i16)(r & 127u32);
#define OP_REINTERPRET(i,j) \
        { \
            union single_bits a; a.f = (f32)q##i; \
            r ^= a.u; \
            a.u = 0x3f800000u32 | (r & 0x007fffffu32); \
            q##i = (FP)a.f; \
            union double_bits b; b.f = (f64)q##j; \
            r ^= (u32)b.u ^ (u32)(b.u >> 32u32); \
            b.u = 0x4000000000000000u64 | ((u64)(r & 31u32) << 48u32); \
            q##j = (FP)b.f; \
        }
#define OP_MEMORY(i,j) \
        { \
            volatile FP local[2]; \
            local[0] = q##i; local[1] = q##j; \
            q##i = local[0] + local[1]; \
            FP *p = (FP *)buffer; \
            p[(n + i) & 31u32] = q##i; \
            q##j = p[(n + i) & 31u32]; \
            float_sink = q##j; \
            q##i = float_sink; \
        }
#define OP_CALLS(i,j) \
        q##i = float_pair(q##i, q##j); q##j = fn(q##j, (FP)(r & 15u32));
#define OP_ZERO(i,j) \
        q##i = (r & 1u32) != 0u32 ? (FP)0u32 : q##i + (FP)1u32;
[[noinline, runtime_only]]
global f64 spill_arithmetic(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_ARITHMETIC)
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_convert(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_CONVERT)
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_reinterpret(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_REINTERPRET)
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_memory(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_MEMORY)
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_copies(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        FP saved = q0;
        q0 = q1;
        q1 = q2;
        q2 = q3;
        q3 = q4;
        q4 = q5;
        q5 = q6;
        q6 = q7;
        q7 = q8;
        q8 = q9;
        q9 = q10;
        q10 = q11;
        q11 = q12;
        q12 = q13;
        q13 = q14;
        q14 = q15;
        q15 = q16;
        q16 = q17;
        q17 = q18;
        q18 = q19;
        q19 = q20;
        q20 = q21;
        q21 = q22;
        q22 = q23;
        q23 = q24;
        q24 = q25;
        q25 = q26;
        q26 = q27;
        q27 = q28;
        q28 = q29;
        q29 = q30;
        q30 = q31;
        q31 = q32;
        q32 = q33;
        q33 = q34;
        q34 = q35;
        q35 = saved;
        if ((r & 1u32) != 0u32) { FP swap = q2; q2 = q3; q3 = swap; }
        else { FP swap = q4; q4 = q5; q5 = swap; }
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_calls(in u32 seed, in u32 rounds) {
    float_fn fn = choose_float(seed);
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_CALLS)
        END_PRESSURE
    }
    CHECKSUM
}

[[noinline, runtime_only]]
global f64 spill_zero(in u32 seed, in u32 rounds) {
    BEGIN_PRESSURE
    for (u32 n = 0u32; n < rounds; ++n) {
        PAIRS(OP_ZERO)
        END_PRESSURE
    }
    CHECKSUM
}

[[abi(CROSS_ABI), noinline, runtime_only]]
global f64 spill_return(in FP bias, in u32 seed) {
    return spill_arithmetic(seed, 3u32) + (f64)bias;
}

// Expected results use wrapping words and IEEE binary32/binary64 arithmetic.
global u32 test_entry() {
#if SINGLE_FLOAT
    if (spill_arithmetic(1u32, 3u32) != 34545.875f64) return 1u32;
#else
    if (spill_arithmetic(1u32, 3u32) != 34545.875f64) return 1u32;
#endif
#if SINGLE_FLOAT
    if (spill_arithmetic(73u32, 3u32) != 153417.875f64) return 2u32;
#else
    if (spill_arithmetic(73u32, 3u32) != 153417.875f64) return 2u32;
#endif
#if SINGLE_FLOAT
    if (spill_arithmetic(12345u32, 3u32) != 29352089.875f64) return 3u32;
#else
    if (spill_arithmetic(12345u32, 3u32) != 29352089.875f64) return 3u32;
#endif
#if SINGLE_FLOAT
#if HAS_TRUNC
    if (spill_convert(1u32, 3u32) != 2093931.0f64) return 4u32;
#else
    if (spill_convert(1u32, 3u32) != 24905.0f64) return 4u32;
#endif
#else
#if HAS_TRUNC
    if (spill_convert(1u32, 3u32) != 2093931.0f64) return 4u32;
#else
    if (spill_convert(1u32, 3u32) != 24905.0f64) return 4u32;
#endif
#endif
#if SINGLE_FLOAT
#if HAS_TRUNC
    if (spill_convert(73u32, 3u32) != 2421139.0f64) return 5u32;
#else
    if (spill_convert(73u32, 3u32) != 161729.0f64) return 5u32;
#endif
#else
#if HAS_TRUNC
    if (spill_convert(73u32, 3u32) != 2421139.0f64) return 5u32;
#else
    if (spill_convert(73u32, 3u32) != 161729.0f64) return 5u32;
#endif
#endif
#if SINGLE_FLOAT
#if HAS_TRUNC
    if (spill_convert(12345u32, 3u32) != 26893219.0f64) return 6u32;
#else
    if (spill_convert(12345u32, 3u32) != 29497073.0f64) return 6u32;
#endif
#else
#if HAS_TRUNC
    if (spill_convert(12345u32, 3u32) != 26893219.0f64) return 6u32;
#else
    if (spill_convert(12345u32, 3u32) != 29497073.0f64) return 6u32;
#endif
#endif
#if SINGLE_FLOAT
    if (spill_reinterpret(1u32, 3u32) != 15564840516.134232f64) return 7u32;
#else
    if (spill_reinterpret(1u32, 3u32) != 15564840516.134232f64) return 7u32;
#endif
#if SINGLE_FLOAT
    if (spill_reinterpret(73u32, 3u32) != 47357335321.368576f64) return 8u32;
#else
    if (spill_reinterpret(73u32, 3u32) != 47357335321.368576f64) return 8u32;
#endif
#if SINGLE_FLOAT
    if (spill_reinterpret(12345u32, 3u32) != 44698241136.298111f64) return 9u32;
#else
    if (spill_reinterpret(12345u32, 3u32) != 44698241136.298111f64) return 9u32;
#endif
#if SINGLE_FLOAT
    if (spill_memory(1u32, 3u32) != 1932978.0f64) return 10u32;
#else
    if (spill_memory(1u32, 3u32) != 1932978.0f64) return 10u32;
#endif
#if SINGLE_FLOAT
    if (spill_memory(73u32, 3u32) != 2066346.0f64) return 11u32;
#else
    if (spill_memory(73u32, 3u32) != 2066346.0f64) return 11u32;
#endif
#if SINGLE_FLOAT
    if (spill_memory(12345u32, 3u32) != 31401690.0f64) return 12u32;
#else
    if (spill_memory(12345u32, 3u32) != 31401690.0f64) return 12u32;
#endif
#if SINGLE_FLOAT
    if (spill_copies(1u32, 3u32) != 18353.0f64) return 13u32;
#else
    if (spill_copies(1u32, 3u32) != 18353.0f64) return 13u32;
#endif
#if SINGLE_FLOAT
    if (spill_copies(73u32, 3u32) != 151721.0f64) return 14u32;
#else
    if (spill_copies(73u32, 3u32) != 151721.0f64) return 14u32;
#endif
#if SINGLE_FLOAT
    if (spill_copies(12345u32, 3u32) != 29487065.0f64) return 15u32;
#else
    if (spill_copies(12345u32, 3u32) != 29487065.0f64) return 15u32;
#endif
#if SINGLE_FLOAT
    if (spill_calls(1u32, 3u32) != 23229.0f64) return 16u32;
#else
    if (spill_calls(1u32, 3u32) != 23229.0f64) return 16u32;
#endif
#if SINGLE_FLOAT
    if (spill_calls(73u32, 3u32) != 158069.0f64) return 17u32;
#else
    if (spill_calls(73u32, 3u32) != 158069.0f64) return 17u32;
#endif
#if SINGLE_FLOAT
    if (spill_calls(12345u32, 3u32) != 29493413.0f64) return 18u32;
#else
    if (spill_calls(12345u32, 3u32) != 29493413.0f64) return 18u32;
#endif
#if SINGLE_FLOAT
    if (spill_zero(1u32, 3u32) != 17687.0f64) return 19u32;
#else
    if (spill_zero(1u32, 3u32) != 17687.0f64) return 19u32;
#endif
#if SINGLE_FLOAT
    if (spill_zero(73u32, 3u32) != 151055.0f64) return 20u32;
#else
    if (spill_zero(73u32, 3u32) != 151055.0f64) return 20u32;
#endif
#if SINGLE_FLOAT
    if (spill_zero(12345u32, 3u32) != 29486399.0f64) return 21u32;
#else
    if (spill_zero(12345u32, 3u32) != 29486399.0f64) return 21u32;
#endif
    if (spill_return((FP)7u32, 1u32) != 34552.875000000000f64) return 100u32;
    return 0u32;
}
