// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define CARRY(NAME, T, VIEW, STEP, WRAP)                                      \
[[noinline]] global u64 NAME(in const T *a, in const T *b, in u32 input) {    \
    T carry = (T)(input & 1u32);                                              \
    u64 hash = 0;                                                             \
    for (u32 i = 0; i < 4u32; ++i) {                                         \
        T x = a[i];                                                           \
        T y = b[i];                                                           \
        T part = x STEP y;                                                   \
        T word = part STEP carry;                                            \
        carry = (T)(WRAP) | (T)(word < part);                                \
        hash ^= (u64)(i64)(VIEW)word;                                                \
    }                                                                        \
    if (carry != 0) return ~((u64)hash);                                     \
    return hash;                                                             \
}
CARRY(carry8, u8, i8, +, part < x)
CARRY(carry16, u16, i16, +, part < x)
CARRY(carry32, u32, i32, +, part < x)
CARRY(carry64, u64, i64, +, part < x)

#define BORROW(NAME, T)                                                       \
[[noinline]] global u64 NAME(in const T *a, in const T *b, in u32 input) {   \
    T borrow = (T)(input & 1u32);                                             \
    T hash = 0;                                                               \
    for (u32 i = 0; i < 4u32; ++i) {                                         \
        T x = a[i];                                                           \
        T y = b[i];                                                           \
        T part = x - y;                                                       \
        T word = part - borrow;                                              \
        borrow = (T)(x < y) | (T)(part < borrow);                            \
        hash ^= word;                                                        \
    }                                                                        \
    if (borrow != 0) return ~((u64)hash);                                    \
    return hash;                                                             \
}
BORROW(borrow8, u8)
BORROW(borrow16, u16)
BORROW(borrow32, u32)
BORROW(borrow64, u64)

[[noinline]] global u64 wide_input(in u32 x, in u32 y, in u32 input) {
    u32 c = input & 3u32;
    u32 first = x + y;
    u32 word = first + c;
    u32 carry = (u32)(first < x) | (u32)(word < first);
    return (u64)word | ((u64)carry << 32);
}

#define CRC(NAME, T, INIT, SHIFT, BIT, POLY)                                  \
[[noinline]] global T NAME(in const u8 *data, in uptr length, in T state) {  \
    for (uptr i = 0; i < length; ++i) {                                        \
        state ^= (T)(INIT);                                                   \
        for (u32 b = 0; b < 8u32; ++b)                                        \
            state = (T)(SHIFT) ^ ((T)(POLY) & ((T)0 - (T)(BIT)));             \
    }                                                                        \
    return state;                                                            \
}
CRC(crc_ieee, u32, data[i], state >> 1, state & 1u32, 0xedb88320u32)
CRC(crc_castagnoli, u32, data[i], state >> 1, state & 1u32, 0x82f63b78u32)
CRC(crc_normal32, u32, (u32)data[i] << 24, state << 1, state >> 31, 0x04c11db7u32)
CRC(crc_normal16, u16, (u16)data[i] << 8, state << 1, state >> 15, 0x1021u16)
CRC(crc_reflected8, u8, data[i], state >> 1, state & 1u8, 0x8cu8)
CRC(crc_normal64, u64, (u64)data[i] << 56, state << 1, state >> 63, 0x42f0e1eba9ea3693u64)
CRC(nonlinear_mask, u32, data[i], state >> 1, (state & (state >> 1)) & 1u32, 0xedb88320u32)
CRC(nonlinear_shift, u32, data[i], state >> (state & 1u32), state & 1u32, 0xedb88320u32)

// Same polynomial as crc_normal32, visible only to the straight-line pass.
[[noinline]] global u32 straight_byte(u32 s) {
#define ADVANCE s = (s << 1) ^ (0x04c11db7u32 & (0u32 - (s >> 31)))
    ADVANCE; ADVANCE; ADVANCE; ADVANCE;
    ADVANCE; ADVANCE; ADVANCE; ADVANCE;
#undef ADVANCE
    return s;
}

// Carry out of the low end becomes the high bit after the shift.
[[noinline]] global u16 serial_byte(u16 x, u8 d) {
    for (u8 i = 0; i < 8; i++) {
        u8 carry;
        if (((x ^ d) & 1) != 0) {
            carry = 1;
            x ^= 0x1022;
        } else carry = 0;
        d >>= 1;
        x >>= 1;
        if (carry) x |= 0x8000;
    }
    return x;
}

[[noinline]] global u16 serial_word(u16 x, u16 d) {
    for (i32 i = 16; i > 0; i--) {
        u16 take = (x ^ d) & 1;
        d >>= 1;
        x = (x >> 1) ^ (0x8811 & -take);
    }
    return x;
}

[[noinline]] global u16 serial_observer(u16 x, u16 *p) {
    for (u32 i = 0; i < 8; ++i) {
        x = (x >> 1) ^ (0x8811 & -(x & 1));
        p[i] = x;
    }
    return x;
}

// The four outgoing input bits produce only one nonzero correction.
[[noinline]] global u8 sparse_linear(in u8 state) {
    state = (u8)(state >> 1) ^ (1u8 & (0u8 - (state & 1u8)));
    state = (u8)(state >> 1) ^ (1u8 & (0u8 - (state & 1u8)));
    state = (u8)(state >> 1) ^ (3u8 & (0u8 - (state & 1u8)));
    state = (u8)(state >> 1) ^ (1u8 & (0u8 - (state & 1u8)));
    return state;
}

// Keep the polynomial and orientation dynamic in the independent reference.
[[noinline]] global u64 crc_oracle(in const u8 *data, in uptr length, in u64 state,
                                   in u64 polynomial, in u32 width, in u32 mode) {
    const u64 mask = width == 64u32 ? ~0u64 : (1u64 << width) - 1u64;
    for (uptr i = 0; i < length; ++i) {
        state ^= mode != 0u32 ? (u64)data[i] : (u64)data[i] << (width - 8u32);
        for (u32 b = 0; b < 8u32; ++b) {
            bool feedback = (bool)0;
            if (mode == 0u32) {
                feedback = (state >> (width - 1u32)) != 0u64;
                state = (state << 1) & mask;
            } else {
                feedback = (state & 1u64) != 0u64;
                if (mode == 2u32) feedback &= (state & 2u64) != 0u64;
                const u32 count = mode == 3u32 ? (u32)(state & 1u64) : 1u32;
                state >>= count;
            }
            if (feedback) state ^= polynomial;
        }
    }
    return state;
}

#define CHECK_WORD(T, WIDTH, ADD, SUB)                                        \
    {                                                                         \
        T a[4];                                                               \
        T b[4];                                                               \
        for (u32 i = 0; i < 4u32; ++i) {                                     \
            a[i] = (T)left[i];                                                \
            b[i] = (T)right[i];                                               \
        }                                                                     \
        u64 add_hash = 0;                                                      \
        u64 sub_hash = 0;                                                      \
        u128 cin = input & 1u32;                                               \
        u128 bin = cin;                                                        \
        for (u32 i = 0; i < 4u32; ++i) {                                     \
            u128 sum = (u128)a[i] + (u128)b[i] + cin;                         \
            u128 difference = (u128)a[i] - (u128)b[i] - bin;                   \
            cin = sum >> WIDTH;                                               \
            bin = difference >> 127;                                          \
            const u64 sign = 1u64 << (WIDTH - 1);                               \
            add_hash ^= (((u64)(T)sum) ^ sign) - sign;                                           \
            sub_hash ^= (u64)(T)difference;                                    \
        }                                                                     \
        if (ADD(a, b, input) != (cin != 0u128 ? ~add_hash : add_hash))          \
            return WIDTH;                                                     \
        if (SUB(a, b, input) != (bin != 0u128 ? ~sub_hash : sub_hash))          \
            return WIDTH + 1;                                                 \
    }

[[noinline]] global u32 check_words(in const u64 *left, in const u64 *right, in u32 input) {
    CHECK_WORD(u8, 8, carry8, borrow8)
    CHECK_WORD(u16, 16, carry16, borrow16)
    CHECK_WORD(u32, 32, carry32, borrow32)
    CHECK_WORD(u64, 64, carry64, borrow64)
    return 0;
}

global u32 test_entry() {
    if (wide_input(~0u32, ~0u32, 3u32) != 0x100000001u64) return 108;
    for (u32 i = 0; i < 256u32; ++i)
        if (sparse_linear((u8)i) != (u8)((i >> 4) ^ ((i >> 3) & 1u32))) return 109;
    u8 buffer[67];
    u64 random = 0x92874e308f31180fu64;
    for (u32 i = 0; i < 67u32; ++i) {
        random = random * 6364136223846793005u64 + 1u64;
        buffer[i] = (u8)(random >> 27);
    }
    for (uptr n = 0; n <= 67u32; ++n) {
        const u32 s = (u32)random ^ (u32)n;
        if (crc_ieee(buffer, n, s) != crc_oracle(buffer, n, s, 0xedb88320u64, 32, 1)) return 100;
        if (crc_castagnoli(buffer, n, s) != crc_oracle(buffer, n, s, 0x82f63b78u64, 32, 1)) return 101;
        if (crc_normal32(buffer, n, s) != crc_oracle(buffer, n, s, 0x04c11db7u64, 32, 0)) return 102;
        if (straight_byte(s ^ ((u32)buffer[0] << 24)) != crc_normal32(buffer, 1, s)) return 114;
        if (crc_normal16(buffer, n, (u16)s) != crc_oracle(buffer, n, (u16)s, 0x1021u64, 16, 0)) return 103;
        if (crc_reflected8(buffer, n, (u8)s) != crc_oracle(buffer, n, (u8)s, 0x8cu64, 8, 1)) return 104;
        if (crc_normal64(buffer, n, random) != crc_oracle(buffer, n, random, 0x42f0e1eba9ea3693u64, 64, 0)) return 105;
        if (nonlinear_mask(buffer, n, s) != crc_oracle(buffer, n, s, 0xedb88320u64, 32, 2)) return 106;
        if (nonlinear_shift(buffer, n, s) != crc_oracle(buffer, n, s, 0xedb88320u64, 32, 3)) return 107;
    }
    for (u32 i = 0; i < 256; ++i) {
        u16 x = (u16)(random + i);
        u16 word = (u16)(257 * i);
        u8 bytes[2] = {(u8)i, (u8)i};
        if (serial_byte(x, bytes[0]) != crc_oracle(bytes, 1, x, 0x8811, 16, 1)) return 110;
        if (serial_word(x, word) != crc_oracle(bytes, 2, x, 0x8811, 16, 1)) return 111;
        u16 trace[8];
        u16 last = serial_observer(x, trace);
        for (u32 j = 0; j < 8; j++) {
            x = (x >> 1) ^ ((x & 1) ? 0x8811 : 0);
            if (trace[j] != x) return 112;
        }
        if (last != x) return 113;
    }
    u64 left[4] = {~0u64, ~0u64, ~0u64, ~0u64};
    u64 right[4] = {0u64, 0u64, 0u64, 0u64};
    u32 check = check_words(left, right, 1);
    if (check != 0) return check;
    check = check_words(right, left, 0);
    if (check != 0) return check;
    for (u32 trial = 0; trial < 256u32; ++trial) {
        for (u32 i = 0; i < 4u32; ++i) {
            random = random * 6364136223846793005u64 + 1u64;
            left[i] = random;
            random = random * 6364136223846793005u64 + 1u64;
            right[i] = random >> (trial & 63u32);
        }
        check = check_words(left, right, trial);
        if (check != 0) return check;
    }
    return 0;
}
