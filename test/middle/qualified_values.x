// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Arguments and results of qualified narrow types, read from wider fields.
// The qualifier belongs to an object and not to the value passed.
struct Mixed { i32 first; i16 half; volatile u32 watched; u32 word; i64 wide; };
static struct Mixed fixed = { 1, -8, 3, 0x81828384u32, -0x1122334455667788i64 };
global struct Mixed changing = { 1, -9, 3, 0x91929394u32, -0x2122334455667788i64 };
global volatile i32 total;

[[noinline]] static void signed_byte(const i8 b) { total += b; }
[[noinline]] static void byte(const u8 b) { total = total * 3 + b; }
[[noinline]] static void half(const u16 b) { total = total * 5 + b; }
[[noinline]] static void word(const i32 b) { total ^= b; }
[[noinline]] static void observed(volatile u8 b) { total = total * 7 + b; }
[[noinline]] static i32 both(const i8 a, u8 b, const volatile i16 c) { return a * 1000 + b * 10 + c; }

[[noinline]] static const i8 low(const struct Mixed* p) { return p->half; }
[[noinline]] static const u16 middle(const struct Mixed* p) { return p->wide >> 16; }
[[noinline]] static const u8 high() { return fixed.word >> 24; }
[[noinline]] static volatile i32 first() { return fixed.wide; }

// Inlined, the result joins two paths and is then compared at its own width.
global i32 levels[4] = { 1, 2, 3, 4 };
static u16 distance(u64 a, u64 b) { return a - b; }
static const u16 chosen(u8 x, i8 y) {
    i32 limit = 1;
    if (distance(x == (y > limit), levels[3] <= 9)) return changing.wide;
    return 0;
}
static void compare(u32 limit, u16 left) { total = ((left > chosen(limit, limit)) < limit) > 0; }

global i32 test_entry() {
    signed_byte(fixed.half);
    if (total != -8) return 1;
    byte(fixed.word);
    if (total != -24 + 0x84) return 2;
    half(fixed.word);
    if (total != 108 * 5 + 0x8384) return 3;
    word(fixed.wide);
    if (total != (34208 ^ (i32)-0x55667788i64)) return 4;
    total = 0;
    byte(fixed.word >> 8);
    observed(fixed.word >> 16);
    if (total != 0x83 * 7 + 0x82) return 5;
    total = 0;
    signed_byte(changing.half);
    byte(changing.word >> 24);
    half(changing.wide >> 16);
    if (total != (-9 * 3 + 0x91) * 5 + 0xaa99) return 6;
    if (both(changing.half, changing.word, changing.wide) != -9000 + 0x94 * 10 - 0x7788) return 7;
    if (low(&changing) != -9 || middle(&changing) != 0xaa99) return 8;
    compare(levels[0], 0x8899u16);
    if (total != 0) return 10;
    compare(levels[0], 0x8878u16);
    if (total != 1) return 11;
    return high() == 0x81 && first() == (i32)-0x55667788i64 ? 0 : 9;
}

global i32 test_main() { return test_entry(); }
