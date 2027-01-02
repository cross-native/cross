// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Fields { u32 a : 2; u32 b : 2; u32 c : 4; u32 d : 8; u32 rest : 16; };
struct Wide { u64 low : 5; u64 flag : 1; u64 mode : 3; u64 kind : 5; u64 offset : 33; };

[[noinline]] global void set_fields(struct Fields *p) { p->a = 2u32; p->b = 2u32; p->c = 5u32; }
[[noinline]] global void change_fields(struct Fields *p) { p->a ^= 1u32; p->b |= 2u32; p->c = ~p->c; }
[[noinline]] global void change_wide(struct Wide *p) {
    p->flag ^= 1u64;
    p->mode = ~p->mode;
    p->mode |= 4u64;
    p->offset ^= 0x80u64;
}
[[noinline]] global u64 low_word(in u64 x) { return (x & 0xffffffff00000000u64) | (u64)((u32)x ^ 0x55u32); }
[[noinline]] global u32 cleared_twice(in u32 w) {
    w = (w & ~3u32) | 2u32;
    w = (w & ~12u32) | 8u32;
    return w;
}
[[noinline]] global u32 complemented(in u32 w) { return ((w & 0xffu32) ^ 0xffu32) | (w & 0xffffff00u32); }
[[noinline]] global u32 moved(in u32 w) { return ((((w >> 5) & 0xffu32) << 3) ^ 0x18u32) | 0x100000u32; }
[[noinline]] global u32 signs(in i32 w) { return ((u32)(w >> 20) & 0xffu32) << 1; }
[[noinline]] global u16 halves(in u16 w) { return (u16)(((u32)w & 0xff00u32) | (((u32)w >> 8) & 0xffu32)); }

[[noinline]] global u32 in_place(in u32 w, in u32 y) { return (w & 0xffffff0fu32) | (y & 0xf0u32); }
[[noinline]] global u32 to_low(in u32 w, in u32 y) { return (w & 0xfffffff0u32) | ((y >> 9) & 0xfu32); }
[[noinline]] global u32 downward(in u32 w, in u32 y) { return (w & 0xffff0fffu32) | ((y >> 9) & 0xf000u32); }
[[noinline]] global u32 upward(in u32 w, in u32 y) { return (w & 0xffff0fffu32) | ((y << 5) & 0xf000u32); }
[[noinline]] global u32 top(in u32 w, in u32 y) { return (w & 0x00ffffffu32) | (y & 0xff000000u32); }
[[noinline]] global u32 half(in u32 w, in u32 y) { return (w & 0xffffu32) | (y & 0xffff0000u32); }
[[noinline]] global u64 middle(in u64 w, in u64 y) {
    return (w & 0xffffff00000fffffu64) | (y & 0x000000fffff00000u64);
}
[[noinline]] global u32 from_wide(in u32 w, in u64 y) { return (w & 0xffff0fffu32) | ((u32)(y >> 40) & 0xf000u32); }
[[noinline]] global void copied(struct Fields *p, const struct Fields *q) { p->a = q->a; p->b = q->b; p->c = q->c; }

// The inserted value lives on, and so does the word that it changes.
[[noinline]] global u32 both(in u32 w, in u32 y) {
    const u32 z = (w & 0xffffff00u32) | (y & 0xffu32);
    return z * 3u32 + w * 5u32 + y;
}

// An operand of its own changes each time around.
[[noinline]] global u32 rows(const u32 *p, in u32 n) {
    u32 x = 0x12345678u32;
    for (u32 i = 0u32; i < n; i = i + 1u32) {
        x = (x & ~0xf0u32) | (p[i] & 0xf0u32);
        x = (x & ~0xfu32) | ((p[i] >> 28) & 0xfu32);
        x = (x & ~0xff00u32) | ((~x) & 0xff00u32);
    }
    return x;
}

[[noinline]] global u32 and_not(in u32 x, in u32 y) { return x & ~y; }
[[noinline]] global u32 not_or(in u32 x, in u32 y) { return ~x | y; }
[[noinline]] global u32 invert_or(in u32 x, in u32 y) { return ~(x | y); }
[[noinline]] global u32 invert_and(in u32 x, in u32 y) { return ~(x & y); }
[[noinline]] global u32 invert_xor(in u32 x, in u32 y) { return ~(x ^ y); }
[[noinline]] global u32 test_mask(in u32 x, in u32 y) {
    if ((x & ~y) != 0u32) return x + y;
    return y;
}
[[noinline]] global u32 shared_not(in u32 x, in u32 y) {
    const u32 n = ~y;
    return (x & n) + n;
}
[[noinline]] global u32 shared_or(in u32 x, in u32 y) {
    const u32 n = x | y;
    return (n >> 1) + ~n;
}

global u32 test_entry() {
    struct Fields f;
    f.a = 1u32;
    f.b = 1u32;
    f.c = 9u32;
    f.d = 0xa5u32;
    f.rest = 0x1234u32;
    change_fields(&f);
    if (f.a != 0u32 || f.b != 3u32 || f.c != 6u32 || f.d != 0xa5u32 || f.rest != 0x1234u32) return 1;
    struct Fields g = f;
    set_fields(&g);
    if (g.a != 2u32 || g.b != 2u32 || g.c != 5u32 || g.d != 0xa5u32 || g.rest != 0x1234u32) return 2;
    copied(&f, &g);
    if (f.a != 2u32 || f.b != 2u32 || f.c != 5u32 || f.d != 0xa5u32 || f.rest != 0x1234u32) return 3;
    struct Wide w;
    w.low = 21u64;
    w.flag = 1u64;
    w.mode = 6u64;
    w.kind = 19u64;
    w.offset = 0x1234567ffu64;
    change_wide(&w);
    if (w.low != 21u64 || w.flag != 0u64 || w.mode != 5u64 || w.kind != 19u64 || w.offset != 0x12345677fu64) return 4;
    if (low_word(0x0123456789abcdefu64) != 0x0123456789abcdbau64) return 5;
    if (cleared_twice(0xffffffffu32) != 0xfffffffau32 || cleared_twice(0u32) != 10u32) return 6;
    if (complemented(0x12345678u32) != 0x12345687u32) return 7;
    if (moved(0xffffffffu32) != 0x1007e0u32 || moved(0u32) != 0x100018u32) return 8;
    if (signs(-1i32) != 0x1feu32 || signs(0x07f00000i32) != 0xfeu32) return 9;
    if (halves(0x12abu16) != 0x1212u16) return 10;
    if (in_place(0x11111111u32, 0xabcdef98u32) != 0x11111191u32) return 11;
    if (to_low(0x11111111u32, 0x1e00u32) != 0x1111111fu32) return 12;
    if (downward(0x11111111u32, 0x1200000u32) != 0x11119111u32) return 13;
    if (upward(0x11111111u32, 0x480u32) != 0x11119111u32) return 14;
    if (top(0x11111111u32, 0xabcdef98u32) != 0xab111111u32) return 15;
    if (half(0x11112222u32, 0xabcdef98u32) != 0xabcd2222u32) return 16;
    if (middle(0x1111111111111111u64, 0xffffffffffffffffu64) != 0x111111fffff11111u64) return 17;
    if (from_wide(0x11111111u32, 0x00a0000000000000u64) != 0x1111a111u32) return 18;
    if (both(0x100u32, 0x207u32) != 0x107u32 * 3u32 + 0x100u32 * 5u32 + 0x207u32) return 19;
    u32 p[3] = { 0xa00000b0u32, 0x700000c0u32, 0x30000040u32 };
    if (rows(p, 3u32) != 0x1234a943u32) return 20;
    const u32 x = 0xaaaaaaaau32, y = 0xccccccccu32;
    if (and_not(x, y) != 0x22222222u32 || not_or(x, y) != 0xddddddddu32) return 21;
    if (invert_or(x, y) != 0x11111111u32 || invert_and(x, y) != 0x77777777u32) return 22;
    if (invert_xor(x, y) != 0x99999999u32) return 23;
    if (test_mask(6u32, 3u32) != 9u32 || test_mask(2u32, 3u32) != 3u32) return 24;
    if (shared_not(x, y) != 0x55555555u32 || shared_or(x, y) != 0x88888888u32) return 25;
    return 0;
}

global u32 test_main() { return test_entry(); }
