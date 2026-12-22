// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(TEST_AAPCS64)
#define VECTOR_ABI "aapcs64"
#elif defined(TEST_WIN64)
#define VECTOR_ABI "ms_abi"
#elif defined(TEST_SYSV)
#define VECTOR_ABI "sysv_abi"
#else
#define VECTOR_ABI "x"
#endif

typedef u128 Unsigned [[ext_vector_type(2)]];
typedef i128 Signed [[vector_size(32)]];
typedef u128 Single [[ext_vector_type(1)]];
#if defined(TEST_AAPCS64)
typedef u128 Group [[ext_vector_type(3)]];
#else
typedef u128 Group [[ext_vector_type(4)]];
#endif
typedef u64 Narrow [[ext_vector_type(2)]];
typedef Unsigned Unaligned [[aligned(1)]];

static volatile Unsigned stored;

[[abi(VECTOR_ABI), noinline]] global Unsigned transform(in Unsigned left,
                                                         in Unsigned right,
                                                         in Unsigned counts) {
    return (left + right) << counts;
}

[[abi(VECTOR_ABI), noinline]] global Signed signed_test(in Signed left, in Signed right) {
    return ((left < right) & (left >> right)) | (left == right);
}

[[abi(VECTOR_ABI), noinline]] global Single single_lane(in Single value) {
    return ~value;
}

[[noinline]] static Unsigned set_lane(in Unsigned value, in uptr index, in u128 replacement) {
    value[index] = replacement;
    return value;
}

[[noinline]] static u128 read_lane(in Unsigned value, in uptr index) {
    return value[index];
}

[[noinline]] static void write_unaligned(in u8* bytes, in Unsigned value) {
    *(Unaligned*)bytes = value;
}

[[noinline]] static Unsigned read_unaligned(in u8* bytes) {
    return *(Unaligned*)bytes;
}

[[noinline]] static Unsigned divide(in Unsigned a, in Unsigned b) {
    return a / b;
}

[[noinline]] static void choose(out Group result, in bool first,
                                 in const Group* a, in const Group* b) {
    result = first ? *a + 1u128 : *b - 1u128;
}

// Compile only: the sum and its carry both read an undefined word.
global u128 unknown_sum(u128 n) {
    u128 x;
    return x + n;
}

global u32 test_main() {
    const u128 word = 1u128 << 64;
    Unsigned a;
    a[0] = word - 1u128;
    a[1] = word + 5u128;
    Unsigned b;
    b[0] = 1u128;
    b[1] = word + 1u128;
    Unsigned counts;
    counts[0] = 1u128;
    counts[1] = 65u128;
    Unsigned result = transform(a, b, counts);
    if (result[0] != 2u128 * word || result[1] != 12u128 * word) return 1u32;
    Signed s;
    s[0] = -(1i128 << 110);
    s[1] = 7i128;
    Signed t;
    t[0] = 65i128;
    t[1] = 7i128;
    Signed mask = signed_test(s, t);
    if (mask[0] != -(1i128 << 45) || mask[1] != -1i128) return 2u32;
    if (single_lane(0u128)[0] != (u128)-1i128) return 3u32;
    stored = set_lane(result, 1uptr, word + 3u128);
    result = stored;
    if (read_lane(result, 0uptr) != word * 2u128 ||
        read_lane(result, 1uptr) != word + 3u128) return 4u32;
    u8 bytes[33];
    write_unaligned(bytes + 1, result);
    Unsigned loaded = read_unaligned(bytes + 1);
    if (loaded[0] != result[0] || loaded[1] != result[1]) return 5u32;
    Narrow narrow = result * 3u128;
    if (narrow[0] != 0u64 || narrow[1] != 9u64) return 6u32;
    Unsigned extended = narrow;
    if (extended[0] != 0u128 || extended[1] != 9u128) return 7u32;
    Unsigned divisors;
    divisors[0] = word;
    divisors[1] = 1u128;
    Unsigned quotients = divide(result, divisors);
    if (quotients[0] != 2u128 || quotients[1] != word + 3u128) return 8u32;
    Group left = word, right = word * 6u128;
    left[2] = word * 2u128;
    right[0] = word * 7u128;
    Group chosen;
    choose(chosen, 1u32, &left, &right);
    if (chosen[0] != word + 1u128 || chosen[2] != word * 2u128 + 1u128) return 9u32;
    choose(chosen, 0u32, &left, &right);
    return chosen[0] == word * 7u128 - 1u128 && chosen[2] == word * 6u128 - 1u128 ? 0u32 : 10u32;
}
