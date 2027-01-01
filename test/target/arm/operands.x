// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 scaled(u32 x, u32 y) { return x + (y << 3); }
[[noinline]] global u32 reverse(u32 x, u32 y) { return (x >> 4) - y; }
[[noinline]] global u32 shifted(u32 x, u32 y, u32 n) { return x | (y << n); }
[[noinline]] global u32 rotate_xor(u32 x, u32 y) { return x ^ ((y >> 7) | (y << 25)); }
[[noinline]] global u32 rotate_left(u32 x, u32 n) { return (x << (n & 31)) | (x >> ((0u32 - n) & 31)); }
[[noinline]] global u32 invert(u32 x) { return ~(x << 5); }
[[noinline]] global u32 clear(u32 x, u32 y) { return x & ~(y >> 11); }
[[noinline]] global u32 wide() { return 0x3789fedcu32; }
[[noinline]] global u32 half() { return 0xabcdu32; }
[[noinline]] global u32 small() { return 0xf000000fu32; }
[[noinline]] global u32 minus() { return 0xfffffeffu32; }
[[noinline]] global u32 byte(u32 x) { return (x >> 8) & 255; }
[[noinline]] global u32 extract(u32 x) { return (x >> 13) & 511; }
[[noinline]] global i32 signed_field(u32 x) { return (i32)(x << 7) >> 19; }
[[noinline]] global u32 insert(u32 x, u32 y) { return (x & ~0xff00u32) | ((y & 255) << 8); }
[[noinline]] global u32 add_half(u32 x, u32 y) { return x + (y & 65535); }
[[noinline]] global u32 negative(i32 x) { return x < -97 ? 5 : 1; }
[[noinline]] global u32 above(i32 x) { return x > 2047 ? 5 : 1; }
[[noinline]] global u32 below(i32 x) { return x < -2047 ? 5 : 1; }
[[noinline]] global u32 within(u32 x) { return x <= 65535 ? 5 : 1; }
[[noinline]] global u32 different(u32 x, u32 y) { return (x ^ y) ? 17 : 2; }

[[noinline]] global u32 repeated(u32 x, u32 n) {
    while (n) {
        x = (x >> 1) ^ 0xedb88320u32;
        --n;
    }
    return x;
}

[[noinline]] global u64 subtract(u32 x, u64 y) {
    return ((u64)x << 7) - y;
}

[[noinline]] global u32 preserve(u32 x, u32 y) {
    u32 merged = (x & ~0xf8000000u32) | (y << 27);
    return x ^ merged;
}

[[noinline]] global u32 cross_byte(u32 x) {
    return (x >> 27) & 255;
}

[[noinline]] global u32 pack(const u16 *x) {
    return ((u32)x[0] << 16) | x[1];
}

[[noinline]] global u32 ranked(u32 a, u32 b, u32 x, u32 y) {
    bool lower = a < b;
    u32 first = lower ? x : y;
    u32 last = lower ? b : a;
    return first + last + (u32)lower;
}

[[noinline]] global i32 extended_shift(u32 x) { return (i32)(i8)x >> 3; }
[[noinline]] global i32 kept_shift(u32 x, i32 *low) {
    *low = (i8)x;
    return (i8)(*low >> 2);
}

[[noinline]] global i32 half_load(const i16 *p) { return *p; }
[[noinline]] global i32 byte_load(const i8 *p) { return *p; }
global i16 signed_half = -1234;
global i8 signed_byte = -71;
global u16 halves[2] = {0x8777, 0x4321};
global volatile u32 input = 0x12345678u32;
[[noinline]] global u64 carry(u64 x) { return x + 1; }

[[noinline]] global void low_parts(u8 *a, u16 *b, u32 x, u32 y) {
    a[0] = (u8)(x + y);
    a[1] = (u8)(x >> 8);
    *b = (u16)(x - y);
}

struct Choice { u8 tag : 7; u8 enabled : 1; u32 yes; u32 no; };

[[noinline]] global u32 choose_field(const struct Choice *p) {
    if (p->enabled) return p->yes;
    return p->no;
}

global i32 test_main() {
    u32 x = input;
    if (scaled(x, 4) != 0x12345698 || reverse(x, 3) != 0x01234564) return 1;
    if (shifted(x, 7, 28) != 0x72345678 || invert(x) != 0xb97530ffu32) return 2;
    if (clear(x, 0xffffffffu32) != 0x12200000u32) return 3;
    if (wide() != 0x3789fedcu32 || half() != 0xabcd || small() != 0xf000000fu32 || minus() != 0xfffffeffu32) return 4;
    if (byte(x) != 0x56 || extract(x) != 0x1a2 || signed_field(x) != 0x345) return 5;
    if (signed_field(0x01000000) != -4096) return 6;
    if (insert(x, 0x12345) != 0x12344578 || add_half(x, 0x10008) != 0x12345680) return 7;
    if (negative(-98) != 5 || negative(-97) != 1 || negative(2147483647) != 1) return 8;
    if (subtract(x, 0x12345678abcdef01u64) != 0xedcba9906e5d4cffu64) return 9;
    if (preserve(x, 0xff) != 0xe8000000u32 || cross_byte(x) != 2) return 10;
    if (pack(halves) != 0x87774321u32) return 11;
    if (repeated(x, 5) != 0xb3f7d89du32) return 12;
    if (ranked(x, x+1, 3, 9) != x+5 || ranked(x, x, 3, 9) != x+9) return 13;
    if (rotate_xor(3, x) != 0xf02468afu32) return 14;
    if (rotate_left(x, 0) != x || rotate_left(x, 32) != x) return 15;
    if (rotate_left(x, 31) != 0x091a2b3c || rotate_left(x, 33) != 0x2468acf0) return 16;
    if (half_load(&signed_half) != -1234 || byte_load(&signed_byte) != -71) return 17;
    u8 bytes[2];
    u16 part;
    low_parts(bytes, &part, x, 0x101);
    if (bytes[0] != 0x79 || bytes[1] != 0x56 || part != 0x5577) return 18;
    if (carry(0xffffffffu64) != 0x100000000u64) return 19;
    i32 low;
    if (extended_shift(x) != 15 || extended_shift(~x) != -16) return 20;
    if (kept_shift(x, &low) != 30 || low != 0x78 || kept_shift(~x, &low) != -31 || low != -0x79) return 21;
    if (above(2047) != 1 || above(2048) != 5 || above(-1) != 1) return 22;
    if (below(-2048) != 5 || below(-2047) != 1 || below(2147483647) != 1) return 23;
    if (within(65535) != 5 || within(65536) != 1 || within(0xffffffffu32) != 1) return 24;
    struct Choice choice = {0};
    choice.yes = 17;
    choice.no = 23;
    if (choose_field(&choice) != 23) return 25;
    choice.enabled = 1;
    if (choose_field(&choice) != 17) return 26;
    return different(x, x) != 2 || different(x, 0) != 17;
}
