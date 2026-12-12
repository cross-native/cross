// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u8 byte_high(u8 *p) { return *p & 0x80; }
[[noinline]] global u8 byte_low(u8 *p) { return 0x40 & *p; }
[[noinline]] global u16 half_high(u16 *p, u16 *dest) {
    u16 bits = *p & 0xc000;
    *dest = bits;
    return bits;
}
[[noinline]] global u16 half_low(u16 *p) { return *p & 0x7000; }

[[noinline]] global i8 signed_high(i8 *p) { return *p & 0xc0; }
[[noinline]] global i8 signed_low(i8 *p) { return *p & 0x60; }
[[noinline]] global i16 signed_half_high(i16 *p) { return *p & 0xc000; }
[[noinline]] global i16 signed_half_low(i16 *p) { return *p & 0x7000; }
[[noinline]] global i32 positive_mask(i16 *p) { return *p & 0xc000; }

[[noinline]] global u8 set_byte(u8 *p) { return *p | 0x80; }
[[noinline]] global u16 flip_half(u16 *p) { return *p ^ 0xc000; }
[[noinline]] global u16 set_half(u16 *p) { return *p | 0x8000; }
[[noinline]] global u8 clear_flag(u8 *p) { return (*p | 1) & ~32; }
[[noinline]] global u8 both(u8 *p, u8 *q) { return *p & *q; }
[[noinline]] global u16 either(u16 *p, u16 *q) { return *p | *q; }
[[noinline]] global u16 different(u16 *p, u16 *q) { return *p ^ *q; }
[[noinline]] global i8 signed_both(i8 *p, i8 *q) { return *p & *q; }
[[noinline]] global i16 signed_either(i16 *p, i16 *q) { return *p | *q; }
[[noinline]] global i16 signed_different(i16 *p, i16 *q) { return *p ^ *q; }
[[noinline]] global i8 signed_flip(i8 *p) { return *p ^ 0x40; }

// The incoming upper bits can differ from the sign or zero extension.
[[noinline]] global i32 observe(u8 a, i8 b, u16 c, i16 d) {
    return a + b + c + d;
}
[[noinline]] global i32 pass_masks(u8 *a, i8 *b, u16 *c, i16 *d) {
    return observe(*a & 0xc0, *b & 0x80, *c | 0x8000, *d & 0xc000);
}
[[noinline]] global i32 compare_masks(i8 *p, u16 *q, i16 *r) {
    return (i8)(*p & 0x80) < 0 && (u16)(*q ^ 0xc000) < 0x4000 &&
           (i16)(*r & 0xc000) < 0;
}
[[noinline]] global i32 mixed(u32 x, u16 *p, i16 *q) {
    i16 s = (i16)(*q | x);
    *q = s;
    return s + (u16)(*p ^ x);
}
[[noinline]] global i16 sign_pair(i32 x, i32 y) {
    return (i16)x ^ (i16)y;
}

// Forwarding exposes both kinds of widening after the casts exist.
[[noinline]] global i64 written(i16 *p, u16 *q) {
    *p = -257;
    i64 a = *p;
    *q = 49152;
    return a + *q;
}
[[noinline]] global u16 low_word(u16 *p) { return *p & 0x1234c003; }

[[noinline]] global i32 choose_byte(u8 *p, u8 *q, i32 c) {
    u8 k;
    if (c) k = *p;
    else k = *q;
    return k + 5;
}
[[noinline]] global i32 choose_half(i16 *p, i16 *q, i32 c) {
    i16 k;
    if (c) k = *p;
    else k = *q;
    return k + 5;
}
[[noinline]] global u8 converted(f32 x) { return (u8)x; }
[[noinline]] global i16 converted_signed(f32 x) { return (i16)x; }

// Both a widened truth and the extension proof apply to this join.
[[noinline]] global i32 truth_join(i32 x, volatile u8 *p) {
    u8 t;
    if (x) { *p = 17; t = 1; }
    else { *p = 5; t = 0; }
    return t + 6;
}

global i32 test_entry() {
    u8 a = 0xd3, b = 0x47;
    i8 c = -13, d = 22;
    u16 e = 0xd012, f = 0x4034, stored = 0;
    i16 g = -2, h = 0x4001;
    if (byte_high(&a) != 128 || byte_low(&a) != 64 || byte_high(&b) != 0) return 1;
    if (half_high(&e, &stored) != 49152 || stored != 49152 || half_low(&e) != 0x5000) return 2;
    if (signed_high(&c) != -64 || signed_low(&c) != 96 || signed_high(&d) != 0) return 3;
    if (signed_half_high(&g) != -16384 || signed_half_low(&g) != 28672 ||
        signed_half_high(&h) != 16384 || positive_mask(&g) != 49152) return 4;
    if (set_byte(&b) != 199 || flip_half(&e) != 0x1012 || set_half(&f) != 0xc034) return 5;
    if (both(&a, &b) != 0x43 || either(&e, &f) != 0xd036 || different(&e, &f) != 0x9026) return 6;
    if (signed_both(&c, &d) != 18 || signed_either(&g, &h) != -1 ||
        signed_different(&g, &h) != -16385 || signed_flip(&c) != -77) return 7;
    if (pass_masks(&a, &c, &f, &g) != 32884) return 8;
    if (!compare_masks(&c, &e, &g) || compare_masks(&d, &e, &g) ||
        compare_masks(&c, &e, &h) || compare_masks(&c, &f, &g)) return 9;
    if (mixed(0x12348000, &f, &h) != 32821 || h != -16383) return 10;
    if (sign_pair(0x12348000, 0x11004000) != -16384) return 11;
    if (written(&g, &stored) != 48895 || g != -257 || stored != 49152) return 12;
    if (low_word(&e) != 49154) return 13;
    if (choose_byte(&a, &b, 1) != 216 || choose_byte(&a, &b, 0) != 76 ||
        choose_half(&g, &h, 1) != -252 || choose_half(&g, &h, 0) != -16378) return 14;
    if (converted(247.5f32) != 247 || converted_signed(-16385.5f32) != -16385) return 15;
    a = 0xf2;
    if (clear_flag(&a) != 0xd3) return 16;
    if (truth_join(1, &a) != 7 || a != 17 || truth_join(0, &a) != 6 || a != 5) return 17;
    return 0;
}

global i32 test_main() { return test_entry(); }
