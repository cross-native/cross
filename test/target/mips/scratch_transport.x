// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each loop keeps sixteen independent words live across an expansion.
// Expected checksums use wrapping integer arithmetic and exact small floats.
#ifndef CROSS_ABI
#if CROSS_WORD64
#define CROSS_ABI "x64"
#else
#define CROSS_ABI "x32"
#endif
#endif
#ifndef GP
#define GP u32
#endif
#ifndef HAS_LL
#define HAS_LL 1
#endif

global volatile u32 input_words[16] = {
    3u32, 5u32, 7u32, 11u32, 13u32, 17u32, 19u32, 23u32,
    29u32, 31u32, 37u32, 41u32, 43u32, 47u32, 53u32, 59u32};
global volatile u32 sink;
global u32 [[atomic]] atomic_word;
typedef u32 byte_word [[aligned(1)]];
global volatile u8 byte_storage[8];
union float_word { f32 f; u32 w; };
struct triple { u32 x; u32 y; u32 z; };
global volatile struct triple triples[2];

[[abi(CROSS_ABI), noinline, runtime_only]]
global u32 two(in u32 a, in u32 b) { sink = a; return a * 3u32 + b; }
[[abi(CROSS_ABI), noinline, runtime_only]]
global u32 four(in u32 a, in u32 b, in u32 c, in u32 d) {
    sink = b; return a + b * 3u32 + c * 5u32 + d * 7u32;
}
[[abi(CROSS_ABI), noinline, runtime_only]]
global u32 five(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e) {
    sink = c; return a + b * 3u32 + c * 5u32 + d * 7u32 + e * 11u32;
}
[[abi(CROSS_ABI), noinline, runtime_only]]
global u32 eight(in u32 a, in u32 b, in u32 c, in u32 d,
                 in u32 e, in u32 f, in u32 g, in u32 h) {
    sink = d;
    return a + b * 3u32 + c * 5u32 + d * 7u32 + e * 11u32 +
           f * 13u32 + g * 17u32 + h * 19u32;
}
[[abi(CROSS_ABI), noinline, runtime_only,
  variadic(GP *gp "gp_arg_area")]]
global u32 unnamed(in u32 a, ...) {
    return a + (u32)gp[0] * 3u32 + (u32)gp[1] * 5u32 +
           (u32)gp[2] * 7u32 + (u32)gp[3] * 11u32 +
           (u32)gp[4] * 13u32 + (u32)gp[5] * 17u32 + (u32)gp[6] * 19u32;
}
typedef u32 (*pair_call)(in u32 a, in u32 b) [[abi(CROSS_ABI)]];
[[noinline, runtime_only]] static pair_call pick(in u32 a) {
    sink = a; return two;
}
[[abi(CROSS_ABI), noinline, runtime_only]]
global u64 wide_five(in u64 a, in u64 b, in u64 c, in u64 d, in u64 e) {
    sink = (u32)b;
    return (a ^ b) + c + d + e;
}
typedef u64 (*wide_call)(in u64 a, in u64 b, in u64 c, in u64 d, in u64 e) [[abi(CROSS_ABI)]];
[[noinline, runtime_only]] static wide_call pick_wide(in u32 seed) {
    sink = seed; return wide_five;
}
[[noinline, runtime_only]] static u64 partial_channels(in wide_call fn, in u64 a) {
    return fn(a, 0x123456789abcdef0u64, 0x100000001u64,
              0x700000009u64, 0x200000003u64) ^ a;
}
[[noinline, runtime_only]] static u32 planned(in u32 a, in u32 b,
                                           in u32 c, in u32 d, in u32 e) {
    return two(a, b) + c * 5u32 + d * 7u32 + e * 11u32;
}

[[noinline, runtime_only]]
static u32 pressure_fpbits(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        union float_word bits; bits.f = (f32)(r & 65535u32) + 1.25f32; r = bits.w;
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_fpselectbits(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        union float_word bits; bits.f = (r & 1u32) != 0u32 ? 1.25f32 : 2.5f32; r ^= bits.w;
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

#if HAS_LL
[[noinline, runtime_only]]
static u32 pressure_float(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        f32 f = (f32)(r & 255u32) + 1.25f32; r = (u32)(f * 4.0f32);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

#endif
#if HAS_LL
[[noinline, runtime_only]]
static u32 pressure_convert(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        f64 f = (f64)(r & 65535u32); r = (u32)(f + 2.0);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

#endif
#if HAS_LL
[[noinline, runtime_only]]
static u32 pressure_wideconvert(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        f64 f = (f64)r; r = (u32)(f * 0.5);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

#endif
#if HAS_LL
[[noinline, runtime_only]]
static u32 pressure_fselect(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        f32 f = (r & 1u32) != 0u32 ? 1.25f32 : 2.5f32; r += (u32)(f * 4.0f32);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

#endif
[[noinline, runtime_only]]
static u32 pressure_select(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = r < 305419896u32 ? r + 37u32 : r ^ 2779096485u32;
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_global(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        sink = r; r = sink ^ input_words[1];
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_unaligned(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        *(volatile byte_word *)&byte_storage[1] = r; r = *(volatile byte_word *)&byte_storage[1];
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_atomic(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        #if HAS_LL
        $::atomic_store(&atomic_word, r, $::memory::relaxed); r = $::atomic_load(&atomic_word, $::memory::relaxed);
        r = $::atomic_fetch_add(&atomic_word, 3u32, $::memory::seq_cst);
#endif
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_aggregate(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        struct triple t = {r, r ^ 23u32, r + 17u32}; triples[0] = t; triples[1] = triples[0]; r = triples[1].y + triples[1].z;
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_rotate(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = $::rotl(r, (n + 3u32) & 31u32) ^ $::rotr(r, 7u32);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_call2(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = two(r, n);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_call4(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = four(r, n, v3, v4);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_call5(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = five(r, n, v3, v4, v5);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_call8(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = eight(r, n, v3, v4, v5, v6, v7, v8);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_variadic(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = unnamed(r, n, v3, v4, v5, v6, v7, v8);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_indirect(in u32 seed, in u32 rounds) {
    pair_call fn = pick(seed);
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = fn(r, n);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_widecall(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = (u32)wide_five((u64)r, 0x123456789abcdef0u64, (u64)n, (u64)v3, (u64)v4);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_wideindirect(in u32 seed, in u32 rounds) {
    wide_call fnwide = pick_wide(seed);
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = (u32)partial_channels(fnwide, (u64)r);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[noinline, runtime_only]]
static u32 pressure_planned(in u32 seed, in u32 rounds) {
    u32 v0 = input_words[0] + seed * 1u32;
    u32 v1 = input_words[1] + seed * 3u32;
    u32 v2 = input_words[2] + seed * 5u32;
    u32 v3 = input_words[3] + seed * 7u32;
    u32 v4 = input_words[4] + seed * 9u32;
    u32 v5 = input_words[5] + seed * 11u32;
    u32 v6 = input_words[6] + seed * 13u32;
    u32 v7 = input_words[7] + seed * 15u32;
    u32 v8 = input_words[8] + seed * 17u32;
    u32 v9 = input_words[9] + seed * 19u32;
    u32 v10 = input_words[10] + seed * 21u32;
    u32 v11 = input_words[11] + seed * 23u32;
    u32 v12 = input_words[12] + seed * 25u32;
    u32 v13 = input_words[13] + seed * 27u32;
    u32 v14 = input_words[14] + seed * 29u32;
    u32 v15 = input_words[15] + seed * 31u32;
    u32 r = seed;
    for (u32 n = 0u32; n < rounds; ++n) {
        r = planned(r, n, v3, v4, v5);
        v0 = (v0 ^ (r + 0u32)) + v1;
        v1 = (v1 ^ (r + 13u32)) + v2;
        v2 = (v2 ^ (r + 26u32)) + v3;
        v3 = (v3 ^ (r + 39u32)) + v4;
        v4 = (v4 ^ (r + 52u32)) + v5;
        v5 = (v5 ^ (r + 65u32)) + v6;
        v6 = (v6 ^ (r + 78u32)) + v7;
        v7 = (v7 ^ (r + 91u32)) + v8;
        v8 = (v8 ^ (r + 104u32)) + v9;
        v9 = (v9 ^ (r + 117u32)) + v10;
        v10 = (v10 ^ (r + 130u32)) + v11;
        v11 = (v11 ^ (r + 143u32)) + v12;
        v12 = (v12 ^ (r + 156u32)) + v13;
        v13 = (v13 ^ (r + 169u32)) + v14;
        v14 = (v14 ^ (r + 182u32)) + v15;
        v15 = (v15 ^ (r + 195u32)) + v0;
        r ^= v15;
    }
    return r + v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}

[[abi(CROSS_ABI), noinline, runtime_only]]
global u32 incoming(in u32 a, in u32 b, in u32 c, in u32 d,
                    in u32 e, in u32 f, in u32 g, in u32 h) {
    return pressure_rotate(a + b, c) + d * 3u32 + e * 5u32 + f * 7u32 + g * 11u32 + h * 13u32;
}
global u32 test_entry() {

    if (pressure_fpbits(1u32, 7u32) != 2630266245u32) return 1u32;
    if (pressure_fpbits(12345u32, 7u32) != 3593723517u32) return 2u32;
    if (pressure_fpbits(2166572391u32, 7u32) != 156830775u32) return 3u32;
    if (pressure_fpselectbits(1u32, 7u32) != 1359578957u32) return 4u32;
    if (pressure_fpselectbits(12345u32, 7u32) != 1695412533u32) return 5u32;
    if (pressure_fpselectbits(2166572391u32, 7u32) != 622850923u32) return 6u32;
#if HAS_LL
    if (pressure_float(1u32, 7u32) != 540660u32) return 7u32;
    if (pressure_float(12345u32, 7u32) != 460458252u32) return 8u32;
    if (pressure_float(2166572391u32, 7u32) != 792248102u32) return 9u32;
#endif
#if HAS_LL
    if (pressure_convert(1u32, 7u32) != 313537u32) return 10u32;
    if (pressure_convert(12345u32, 7u32) != 458598873u32) return 11u32;
    if (pressure_convert(2166572391u32, 7u32) != 787633611u32) return 12u32;
#endif
#if HAS_LL
    if (pressure_wideconvert(1u32, 7u32) != 200088u32) return 13u32;
    if (pressure_wideconvert(12345u32, 7u32) != 392894230u32) return 14u32;
    if (pressure_wideconvert(2166572391u32, 7u32) != 297861958u32) return 15u32;
#endif
#if HAS_LL
    if (pressure_fselect(1u32, 7u32) != 313439u32) return 16u32;
    if (pressure_fselect(12345u32, 7u32) != 449979047u32) return 17u32;
    if (pressure_fselect(2166572391u32, 7u32) != 3202934513u32) return 18u32;
#endif
    if (pressure_select(1u32, 7u32) != 573279u32) return 19u32;
    if (pressure_select(12345u32, 7u32) != 450167207u32) return 20u32;
    if (pressure_select(2166572391u32, 7u32) != 3696364231u32) return 21u32;
    if (pressure_global(1u32, 7u32) != 291815u32) return 22u32;
    if (pressure_global(12345u32, 7u32) != 450245119u32) return 23u32;
    if (pressure_global(2166572391u32, 7u32) != 3202963093u32) return 24u32;
    if (pressure_unaligned(1u32, 7u32) != 624461u32) return 25u32;
    if (pressure_unaligned(12345u32, 7u32) != 449704245u32) return 26u32;
    if (pressure_unaligned(2166572391u32, 7u32) != 3202347883u32) return 27u32;
    if (pressure_atomic(1u32, 7u32) != 624461u32) return 28u32;
    if (pressure_atomic(12345u32, 7u32) != 449704245u32) return 29u32;
    if (pressure_atomic(2166572391u32, 7u32) != 3202347883u32) return 30u32;
    if (pressure_aggregate(1u32, 7u32) != 30990621u32) return 31u32;
    if (pressure_aggregate(12345u32, 7u32) != 1456127861u32) return 32u32;
    if (pressure_aggregate(2166572391u32, 7u32) != 2801173599u32) return 33u32;
    if (pressure_rotate(1u32, 7u32) != 1425071762u32) return 34u32;
    if (pressure_rotate(12345u32, 7u32) != 3739024647u32) return 35u32;
    if (pressure_rotate(2166572391u32, 7u32) != 979581951u32) return 36u32;
    if (pressure_call2(1u32, 7u32) != 494123018u32) return 37u32;
    if (pressure_call2(12345u32, 7u32) != 2716242034u32) return 38u32;
    if (pressure_call2(2166572391u32, 7u32) != 2835233532u32) return 39u32;
    if (pressure_call4(1u32, 7u32) != 3263415753u32) return 40u32;
    if (pressure_call4(12345u32, 7u32) != 3156513345u32) return 41u32;
    if (pressure_call4(2166572391u32, 7u32) != 1099407083u32) return 42u32;
    if (pressure_call5(1u32, 7u32) != 2661624916u32) return 43u32;
    if (pressure_call5(12345u32, 7u32) != 151487204u32) return 44u32;
    if (pressure_call5(2166572391u32, 7u32) != 2980335716u32) return 45u32;
    if (pressure_call8(1u32, 7u32) != 1905097657u32) return 46u32;
    if (pressure_call8(12345u32, 7u32) != 492205633u32) return 47u32;
    if (pressure_call8(2166572391u32, 7u32) != 1145010099u32) return 48u32;
    if (pressure_variadic(1u32, 7u32) != 1905097657u32) return 49u32;
    if (pressure_variadic(12345u32, 7u32) != 492205633u32) return 50u32;
    if (pressure_variadic(2166572391u32, 7u32) != 1145010099u32) return 51u32;
    if (pressure_indirect(1u32, 7u32) != 494123018u32) return 52u32;
    if (pressure_indirect(12345u32, 7u32) != 2716242034u32) return 53u32;
    if (pressure_indirect(2166572391u32, 7u32) != 2835233532u32) return 54u32;
    if (pressure_widecall(1u32, 7u32) != 616764177u32) return 55u32;
    if (pressure_widecall(12345u32, 7u32) != 147566873u32) return 56u32;
    if (pressure_widecall(2166572391u32, 7u32) != 1857200359u32) return 57u32;
    if (pressure_wideindirect(1u32, 7u32) != 3485933952u32) return 58u32;
    if (pressure_wideindirect(12345u32, 7u32) != 3109594376u32) return 59u32;
    if (pressure_wideindirect(2166572391u32, 7u32) != 725890010u32) return 60u32;
    if (pressure_planned(1u32, 7u32) != 770547272u32) return 61u32;
    if (pressure_planned(12345u32, 7u32) != 3889308248u32) return 62u32;
    if (pressure_planned(2166572391u32, 7u32) != 563211776u32) return 63u32;
    if (incoming(3u32, 4u32, 7u32, 11u32, 13u32, 17u32, 19u32, 23u32) != 1001841307u32) return 99u32;
    return 0u32;
}
