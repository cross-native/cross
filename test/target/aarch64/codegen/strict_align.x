// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[packed]] struct packed_values {
    u8 guard;
    i16 half;
    u32 word;
    u64 wide;
    i128 pair;
    u8 last;
};

typedef u64 byte_u64 [[aligned(1)]];
typedef u64 half_u64 [[aligned(2)]];
typedef u64 word_u64 [[aligned(4)]];

volatile struct packed_values globals[3] = {};

[[noinline]] static void write(in volatile struct packed_values *p, in u64 seed) {
    p->guard = 0xabu8;
    p->half = -1234i16;
    p->word = 0x89abcdefu32;
    p->wide = seed;
    p->pair = ((i128)seed << 64) | (i128)0xfedcba9876543210u64;
    p->last = 0xcdu8;
}
[[noinline]] static u32 check(in const volatile struct packed_values *p, in u64 seed) {
    if (p->guard != 0xabu8 || p->last != 0xcdu8) return 1u32;
    if ((i64)p->half != -1234i64) return 2u32;
    if ((u64)p->word != 0x89abcdefu64) return 3u32;
    if (p->wide != seed) return 4u32;
    if (p->pair != (((i128)seed << 64) | (i128)0xfedcba9876543210u64)) return 5u32;
    return 0u32;
}
[[noinline]] global u64 byte_read(in const byte_u64 *p) { return *p; }
[[noinline]] static void byte_write(in byte_u64 *p, in u64 value) { *p = value; }
[[noinline]] static u64 half_read(in const half_u64 *p) { return *p; }
[[noinline]] static void half_write(in half_u64 *p, in u64 value) { *p = value; }
[[noinline]] static u64 word_read(in const word_u64 *p) { return *p; }
[[noinline]] static void word_write(in word_u64 *p, in u64 value) { *p = value; }

[[noinline]] static struct packed_values copy(in struct packed_values p) { return p; }

// Floating members gather their bytes in general registers.
[[packed]] struct packed_floats {
    u8 guard;
    f32 single;
    f64 double;
};
volatile struct packed_floats floats = {};
[[noinline]] static void write_floats(in volatile struct packed_floats *p, in f32 s, in f64 d) {
    p->single = s;
    p->double = d;
}
[[noinline]] static f64 read_floats(in const volatile struct packed_floats *p) {
    return (f64)p->single + p->double;
}

global u32 test_main() {
    for (u32 i = 0u32; i < 3u32; ++i) {
        write(&globals[i], 0x8123456789abcdefu64 + i);
        if (check(&globals[i], 0x8123456789abcdefu64 + i) != 0u32) return 1u32;
    }
    struct packed_values local;
    write(&local, 0x8877665544332211u64);
    struct packed_values other = copy(local);
    if (check(&other, 0x8877665544332211u64) != 0u32) return 2u32;
    u8 buffer[40] [[aligned(8)]];
    for (u32 i = 0u32; i < 40u32; ++i) buffer[i] = 0xa5u8;
    byte_write((byte_u64 *)&buffer[1], 0x0123456789abcdefu64);
    if (byte_read((const byte_u64 *)&buffer[1]) != 0x0123456789abcdefu64) return 3u32;
    if (buffer[0] != 0xa5u8 || buffer[9] != 0xa5u8) return 4u32;
    half_write((half_u64 *)&buffer[10], 0xfedcba9876543210u64);
    if (half_read((const half_u64 *)&buffer[10]) != 0xfedcba9876543210u64) return 5u32;
    word_write((word_u64 *)&buffer[20], 0x8877665544332211u64);
    if (word_read((const word_u64 *)&buffer[20]) != 0x8877665544332211u64) return 6u32;
    if (buffer[18] != 0xa5u8 || buffer[19] != 0xa5u8 || buffer[28] != 0xa5u8) return 7u32;
    floats.guard = 0x5au8;
    write_floats(&floats, 1.5f32, -2.25);
    if (read_floats(&floats) != -0.75 || floats.guard != 0x5au8) return 8u32;
    return 0u32;
}
