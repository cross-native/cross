// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]]
static u16 high_half(in u32 word) {
    return (u16)(word >> 16);
}

[[runtime_only, noinline]]
global u32 read_half(in u32 word) {
    return (u32)high_half(word) + 1u32;
}

[[runtime_only, noinline]]
global u32 positive_remainder(in u32 word, in i32 divisor) {
    return (u32)(u16)((i32)(word & 65535u32) % divisor);
}

[[runtime_only, noinline]]
global u32 negative_remainder(in i32 value, in i32 divisor) {
    return (u32)(u16)(value % divisor);
}

[[runtime_only, noinline]]
global u32 narrow_and(in u32 word, in u32 mask) {
    return (u32)(u16)(word & (mask >> 16));
}

// The shift drops every bit that an extension would fill in, or all but one.
[[runtime_only, noinline]]
global u32 packed(in i32 first, in i32 second, in u32 low) {
    i16 high = (i16)first;
    if (low > 9u32) high = (i16)second;
    return ((u32)(i32)high << 16) + low;
}

[[runtime_only, noinline]]
global u32 packed_bit(in i32 first, in i32 second, in u32 low) {
    i16 high = (i16)first;
    if (low > 9u32) high = (i16)second;
    return ((u32)(i32)high << 15) + low;
}

// On o32 each callee returns two words. Their order at the join
// must agree with the byte order that each call uses.
[[runtime_only, noinline, weak]]
global u64 first_pair(in u32 x) {
    return ((u64)x << 32) | 0x87654321u64;
}

[[runtime_only, noinline, weak]]
global u64 second_pair(in u32 x) {
    return 0x1234567800000000u64 | (u64)x;
}

[[runtime_only, noinline]]
global u32 joined_words(in u32 x) {
    u64 pair;
    if ((x & 1u32) != 0u32) pair = first_pair(x);
    else pair = second_pair(x);
    return ((u32)(pair >> 32) << 3) ^ (u32)pair;
}

// The input to the join is also a source variable across a call.
[[runtime_only, noinline]]
global u64 chosen_pair(in u32 x) {
    u64 result = first_pair(x);
    if ((u32)(result >> 32) != 0u32 && x != 10u32) {
        const u64 replacement = second_pair(x);
        first_pair((u32)result);
        result = replacement;
    }
    return result;
}

// Native doubleword stores can use a pair of word stores for plain
// memory when the two words are already available.
[[runtime_only, noinline]]
global void store_words(u64 *p, u32 hi, u32 lo) {
    const u64 assembled = ((u64)hi << 32) | lo;
    p[1] = assembled;
}

[[runtime_only, noinline]]
global void store_result(u64 *p, u32 x) {
    p[0] = first_pair(x);
}

[[runtime_only, noinline]]
global void store_volatile(volatile u64 *p, u32 hi, u32 lo) {
    p[0] = ((u64)hi << 32) | lo;
}

[[runtime_only, noinline]]
global void store_unsigned(u64 *p, u32 x) {
    p[-1] = x;
}

[[runtime_only, noinline]]
global void store_parameter(u64 *p, u64 x) {
    *p = x;
}

[[runtime_only, noinline]]
global void store_twice(u64 *p, u32 hi, u32 lo) {
    const u64 both = ((u64)hi << 32) | lo;
    p[0] = both;
    p[1] = both;
}

// Both reads must stay before the intervening store.
[[runtime_only, noinline]]
global u32 read_words(u64 *p) {
    const u64 loaded = p[-1];
    p[-1] = 0u64;
    return (u32)(loaded >> 32) + ((u32)loaded << 1);
}

[[runtime_only, noinline]]
global u32 read_volatile(volatile u64 *p) {
    const u64 value = *p;
    return (u32)(value >> 32) + ((u32)value << 1);
}

[[runtime_only, noinline]]
global u64 read_result(const u64 *p) {
    return p[1];
}

[[runtime_only, noinline]]
global u32 stacked(u32 a, u32 b, u32 c, u32 d, u64 value) {
    return (u32)(value >> 32) + (u32)value + a + b + c + d;
}

[[runtime_only, noinline]]
global u32 read_stacked(const u64 *p) {
    return stacked(1, 2, 3, 4, p[0]);
}

global u32 test_entry() {
    if (read_half(0xffff8276u32) != 65536u32) return 1u32;
    if (read_half(0x1234fedcu32) != 4661u32) return 2u32;
    if (positive_remainder(0xdeadfffdu32, -32769) != 32764u32) return 3u32;
    if (positive_remainder(0xdeadfffdu32, 100000) != 65533u32) return 4u32;
    if (negative_remainder(-65538, 32769) != 0u32) return 5u32;
    if (negative_remainder(-65535, -4) != 65533u32) return 6u32;
    if (narrow_and(0xfedcff00u32, 0xffff6789u32) != 65280u32) return 7u32;
    if (packed(0x18001, 0x27ffe, 9u32) != 0x80010009u32) return 8u32;
    if (packed(0x18001, 0x27ffe, 10u32) != 0x7ffe000au32) return 9u32;
    if (packed_bit(0x18001, 0x27ffe, 9u32) != 0xc0008009u32) return 10u32;
    if (packed_bit(0x18001, 0x27ffe, 10u32) != 0x3fff000au32) return 11u32;
    if (joined_words(3u32) != 0x87654339u32) return 12u32;
    if (joined_words(8u32) != 0x91a2b3c8u32) return 13u32;
    if (chosen_pair(3u32) != 0x1234567800000003u64) return 14u32;
    if (chosen_pair(10u32) != 0xa87654321u64) return 15u32;
    u64 data[2];
    store_words(data, 0x12345678u32, 0xfedcba98u32);
    store_result(data, 0x98765432u32);
    if (data[0] != 0x9876543287654321u64) return 16u32;
    if (data[1] != 0x12345678fedcba98u64) return 17u32;
    store_unsigned(data + 1, 0x8000abcdu32);
    store_volatile(data + 1, 0xfedcba98u32, 0x98765432u32);
    if (data[0] != 0x8000abcdu64) return 18u32;
    if (data[1] != 0xfedcba9898765432u64) return 19u32;
    store_parameter(data, 0x89abcdefcafebabeu64);
    if (data[0] != 0x89abcdefcafebabeu64) return 20u32;
    store_twice(data, 0x87654321u32, 0x12345678u32);
    if (data[0] != 0x8765432112345678u64 || data[0] != data[1]) return 21u32;
    if (read_result(data) != 0x8765432112345678u64) return 22u32;
    const u32 expected = 0x87654321u32 + 2u32 * 0x12345678u32;
    if (read_volatile(data) != expected) return 23u32;
    if (read_stacked(data) != 0x999999a3u32) return 24u32;
    if (read_words(data + 1) != expected || data[0] != 0u64) return 25u32;
    return 0u32;
}
