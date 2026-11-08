// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops whose x86-64 code tests a count's own decrement after its latch
// joins the body, reads memory as a subtrahend or as a widened dword,
// rotates into another register, keeps a running sum in its register,
// indexes memory through a u32 counter's own register, and materializes a
// select's constant before the loop. test_entry returns zero when every
// result matches a reference built from noinline helpers; it runs with
// -fno-eval-calls, so that the calls run.

[[noinline]] global u32 pick(in bool condition, in u32 truth, in u32 falsity) {
    return condition ? truth : falsity;
}
[[noinline]] global i32 minus(in i32 left, in i32 right) { return left - right; }
[[noinline]] global u64 plus(in u64 left, in u64 right) { return left + right; }
[[noinline]] global u64 rotate(in u64 value, in u32 count) {
    return (value << count) | (value >> (64u32 - count));
}
[[noinline]] global u32 rotate32(in u32 value, in u32 count) {
    return (value << count) | (value >> (32u32 - count));
}
[[noinline]] global i64 widen_signed(in i32 value) { return (i64)value; }
[[noinline]] global u64 widen_unsigned(in u32 value) { return (u64)value; }

static i32 ring[55];
static i32 reference_ring[55];

// A subtractive generator: u32 ring indices that select, a memory
// subtrahend, a sign test, and a count that the body never reads.
[[noinline]] global u32 generate(in u32 seed, in uptr iterations) {
    for (u32 k = 0u32; k < 55u32; ++k) {
        seed = seed * 1664525u32 + 1013904223u32;
        ring[k] = (i32)(seed >> 1);
    }
    u32 a = 0u32;
    u32 b = 31u32;
    u32 bits = 0u32;
    for (uptr n = 0; n < iterations; ++n) {
        a = a == 0u32 ? 54u32 : a - 1u32;
        b = b == 0u32 ? 54u32 : b - 1u32;
        i32 v = ring[a] - ring[b];
        if (v < 0) {
            v = v + 2147483647;
        }
        ring[a] = v;
        bits = bits ^ (u32)v;
    }
    return bits;
}

[[noinline]] global u32 generate_reference(in u32 seed, in uptr iterations) {
    for (u32 k = 0u32; k < 55u32; ++k) {
        seed = seed * 1664525u32 + 1013904223u32;
        reference_ring[k] = (i32)(seed >> 1);
    }
    u32 a = 0u32;
    u32 b = 31u32;
    u32 bits = 0u32;
    for (uptr n = 0; n < iterations; ++n) {
        a = pick(a == 0u32, 54u32, a - 1u32);
        b = pick(b == 0u32, 54u32, b - 1u32);
        i32 v = minus(reference_ring[a], reference_ring[b]);
        if (v < 0) {
            v = minus(v, -2147483647);
        }
        reference_ring[a] = v;
        bits = bits ^ (u32)v;
    }
    return bits;
}

// A running sum that is stored and folded, as a prefix scan.
[[noinline]] global u64 scan(in const u64 *source, in u64 *destination,
                             in uptr count, in u64 carry) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        carry = carry + source[index];
        destination[index] = carry;
        result = result ^ (carry + index);
    }
    return result;
}

[[noinline]] global u64 scan_reference(in const u64 *source,
                                       in u64 *destination, in uptr count,
                                       in u64 carry) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        carry = plus(carry, source[index]);
        destination[index] = carry;
        result = result ^ plus(carry, index);
    }
    return result;
}

// A rotated prefix whose rotate source stays live.
[[noinline]] global u64 prefix_rotate(in const u64 *source, in u64 *destination,
                                      in uptr count, in u64 carry) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        carry = (carry << 7) | (carry >> 57);
        carry = carry ^ source[index];
        destination[index] = carry;
        result = result + (carry ^ index);
    }
    return result;
}

[[noinline]] global u64 prefix_rotate_reference(in const u64 *source,
                                                in u64 *destination,
                                                in uptr count, in u64 carry) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        carry = rotate(carry, 7u32) ^ source[index];
        destination[index] = carry;
        result = plus(result, carry ^ index);
    }
    return result;
}

[[noinline]] global u64 rotate_kept(in u64 value) {
    return ((value << 7) | (value >> 57)) ^ value;
}
[[noinline]] global u32 rotate_kept32(in u32 value) {
    return ((value << 13) | (value >> 19)) ^ value;
}
[[noinline]] global u64 rotate_right_kept(in u64 value) {
    return ((value >> 9) | (value << 55)) + value;
}

// Pairs gathered through masked indices.
[[noinline]] global u64 gather_pairs(in const u64 *data, in const u64 *indices,
                                     in uptr count) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        uptr first = indices[index] & (count - 1);
        uptr second = (first + 17) & (count - 1);
        result = result + ((data[first] * 3u64) ^ data[second]);
    }
    return result;
}

[[noinline]] global u64 gather_pairs_reference(in const u64 *data,
                                               in const u64 *indices,
                                               in uptr count) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        uptr first = indices[index] & (count - 1);
        uptr second = plus(first, 17) & (count - 1);
        result = plus(result, plus(data[first], plus(data[first], data[first])) ^
                                  data[second]);
    }
    return result;
}

// Dword elements that widen as they load.
[[noinline]] global i64 widen(in const i32 *data, in const u32 *unsigned_data,
                              in uptr count) {
    i64 sum = 0;
    for (uptr index = 0; index < count; ++index) {
        sum = sum ^ ((i64)data[index] * 65208) ^
              (i64)((u64)unsigned_data[index] << 3);
    }
    return sum;
}

[[noinline]] global i64 widen_reference(in const i32 *data,
                                        in const u32 *unsigned_data,
                                        in uptr count) {
    i64 sum = 0;
    for (uptr index = 0; index < count; ++index) {
        sum = sum ^ (widen_signed(data[index]) * 65208) ^
              (i64)(widen_unsigned(unsigned_data[index]) << 3);
    }
    return sum;
}

// One masked value that two selects test, with flag-writing arithmetic
// between them.
[[noinline]] global u32 twice_tested(in u32 word, in u32 n) {
    for (u32 i = 0u32; i < 3u32; ++i) {
        if (((n + i) & 1u32) != 0u32) {
            word ^= 1985229328u32;
        } else {
            word += n + i;
        }
    }
    return word;
}

[[noinline]] global u32 twice_tested_reference(in u32 word, in u32 n) {
    for (u32 i = 0u32; i < 3u32; ++i) {
        word = pick(((n + i) & 1u32) != 0u32, word ^ 1985229328u32,
                    word + n + i);
    }
    return word;
}

// Selects of two arms of one loaded value, unrolled: each arm's operation
// stays next to the select that reads it, so the loop needs no spills even
// with the few volatile registers of Win64.
[[noinline]] global u64 select_sum(in const u64 *data, in uptr count,
                                   in u64 offset) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        u64 value = data[index] + offset;
        if (value < 9223372036854775808u64) {
            result = result + value * 5u64;
        } else {
            result = result + (value ^ 11400714819323198485u64);
        }
    }
    return result;
}

[[noinline]] global u64 select_sum_reference(in const u64 *data, in uptr count,
                                             in u64 offset) {
    u64 result = 0u64;
    for (uptr index = 0; index < count; ++index) {
        u64 value = plus(data[index], offset);
        result = plus(result, value < 9223372036854775808u64
                                  ? plus(plus(value, value), plus(plus(value, value), value))
                                  : value ^ 11400714819323198485u64);
    }
    return result;
}

// A loop that XORs a u128 constant into an accumulator a variable number
// of times (a differential-testing kernel). Packed x86-64 lanes are at most
// 64 bits wide, so the loop stays scalar even where AVX2 offers two 128-bit
// lanes per register.
[[noinline]] global u32 wide_xor(in u32 a, in u32 b, in u32 c) {
    u64 A = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 B = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 t1 = ((u64)((i64)((i8)(((u64)(((i64)A) >> 51)) * (((u64)((i64)((i32)b))) % (A | 0x1u64))))));
    u128 t2 = (((~((u128)t1)) + (0x24u128 + 0xfffffffffffffffffffffffffffffbf8u128)) << 21);
    for (u32 i = 0u32; i < (c & 0x7u32); i = i + 1u32) { t2 = (t2 ^ 0x901935a452c9644dd1cd22bbea7f74e4u128); }
    u128 t3 = (((t2 - (((u128)A) & t2)) >> 83) + ((((((u128)B) << 64) & t2) | (((u128)A) * t2)) * t2));
    u64 t4 = t1;
    u128 t5 = ((((t2 & ((u128)t1)) >> (((!((a & ((u32)B)) == 0x0u32)) ? 0xb3u32 : 0xb4u32) & 0x7fu32)) - ((t3 >> 31) & (t2 >> 112))) ^ (((t3 << 36) | (t2 - ((u128)t1))) & (((((u128)A) << 7) << (((u32)$::bswap(((u16)b))) & 0x7fu32)) | (~t2))));
    return (u32)(t1 ^ (t1 >> 32)) ^ (u32)(t4 ^ (t4 >> 32)) ^ (u32)(t2 ^ (t2 >> 32) ^ (t2 >> 64) ^ (t2 >> 96)) ^ (u32)(t3 ^ (t3 >> 32) ^ (t3 >> 64) ^ (t3 >> 96)) ^ (u32)(t5 ^ (t5 >> 32) ^ (t5 >> 64) ^ (t5 >> 96));
}

static const u32 wide_inputs[18] = {
    0x1u32, 0x3u32, 0x5u32, 0x7u32, 0x2u32, 0x0u32,
    0xffffffffu32, 0x80000000u32, 0x7fffffffu32,
    0x12345678u32, 0x9abcdef0u32, 0x2bu32,
    0x80000000u32, 0xffffffffu32, 0x10u32, 0xfu32, 0x10u32, 0x21u32,
};
static const u32 wide_results[6] = {
    0x06a20d9bu32, 0x1eb8d6acu32, 0xe5ab44afu32,
    0x28a4ed50u32, 0xfa9cee9du32, 0xa776c562u32,
};

// A pointer chase: the masked load's result takes the register of the index
// it replaces, since the mask stays live, so the loop needs no copy.
[[noinline]] global u64 chase(in const u64 *next, in uptr count, in uptr steps) {
    uptr slot = 0;
    u64 sum = 0u64;
    for (uptr n = 0; n < steps; ++n) {
        slot = next[slot] & (count - 1);
        sum = sum ^ slot;
    }
    return sum;
}

[[noinline]] global uptr masked_load(in const u64 *next, in uptr slot, in uptr count) {
    return next[slot] & (count - 1);
}

[[noinline]] global u64 chase_reference(in const u64 *next, in uptr count,
                                        in uptr steps) {
    uptr slot = 0;
    u64 sum = 0u64;
    for (uptr n = 0; n < steps; ++n) {
        slot = masked_load(next, slot, count);
        sum = sum ^ slot;
    }
    return sum;
}

// A u32 counter that indexes memory and is read as a value.
[[noinline]] global void offset_copy(in const u32 *source, in u32 *destination,
                                     in u32 count) {
    for (u32 k = 0u32; k < count; ++k) {
        destination[k] = source[k] + k;
    }
}

static u64 values[64];
static u64 indices[64];
static u64 results[64];
static u64 reference_results[64];
static i32 dwords[64];
static u32 unsigned_dwords[64];
static u32 copied[64];

global u32 test_entry() {
    u64 state = 11400714819323198485u64;
    for (uptr k = 0; k < 64; ++k) {
        state = state ^ (state >> 12);
        state = state ^ (state << 25);
        state = state ^ (state >> 27);
        values[k] = state * 2685821657736338717u64;
        indices[k] = state >> 7;
        dwords[k] = (i32)(u32)(state >> 13);
        unsigned_dwords[k] = (u32)(state >> 29);
    }
    if (generate(12345u32, 1000) != generate_reference(12345u32, 1000)) {
        return 1u32;
    }
    if (generate(7u32, 0) != generate_reference(7u32, 0)) return 2u32;
    if (generate(7u32, 1) != generate_reference(7u32, 1)) return 3u32;
    for (uptr count = 0; count <= 9; ++count) {
        if (scan(values, results, count, 3u64) !=
            scan_reference(values, reference_results, count, 3u64)) {
            return 4u32;
        }
        for (uptr k = 0; k < count; ++k) {
            if (results[k] != reference_results[k]) return 5u32;
        }
        if (prefix_rotate(values, results, count, values[63]) !=
            prefix_rotate_reference(values, reference_results, count,
                                    values[63])) {
            return 6u32;
        }
        for (uptr k = 0; k < count; ++k) {
            if (results[k] != reference_results[k]) return 7u32;
        }
        if (widen(dwords, unsigned_dwords, count) !=
            widen_reference(dwords, unsigned_dwords, count)) {
            return 8u32;
        }
        if (chase(indices, 64, count * 7) != chase_reference(indices, 64, count * 7)) {
            return 17u32;
        }
        if (select_sum(values, count, values[count]) !=
            select_sum_reference(values, count, values[count])) {
            return 15u32;
        }
        offset_copy(unsigned_dwords, copied, (u32)count);
        for (uptr k = 0; k < count; ++k) {
            if (copied[k] != unsigned_dwords[k] + (u32)k) return 9u32;
        }
    }
    for (uptr count = 1; count <= 64; count = count * 2) {
        if (gather_pairs(values, indices, count) !=
            gather_pairs_reference(values, indices, count)) {
            return 10u32;
        }
    }
    for (uptr k = 0; k < 6; ++k) {
        if (wide_xor($::runtime(wide_inputs[3 * k]),
                     $::runtime(wide_inputs[3 * k + 1]),
                     $::runtime(wide_inputs[3 * k + 2])) != wide_results[k]) {
            return 16u32;
        }
    }
    for (uptr k = 0; k < 64; ++k) {
        const u64 value = values[k];
        if (twice_tested((u32)value, (u32)k) !=
            twice_tested_reference((u32)value, (u32)k)) {
            return 14u32;
        }
        if (rotate_kept(value) != (rotate(value, 7u32) ^ value)) return 11u32;
        if (rotate_kept32((u32)value) !=
            (rotate32((u32)value, 13u32) ^ (u32)value)) {
            return 12u32;
        }
        if (rotate_right_kept(value) != plus(rotate(value, 55u32), value)) {
            return 13u32;
        }
    }
    return 0u32;
}
