// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that move between a register, a local in memory, and a global, and
// constants that go to one place, need no register in between.

struct mixed { i8 b; i16 h; i32 w; i64 d; f32 s; f64 l; };

[[noinline]] static void bump8(in i8 *p) { *p += 1i8; }
[[noinline]] static void bump16(in u16 *p) { *p += 1u16; }
[[noinline]] static void bump32(in i32 *p) { *p += 1; }
[[noinline]] static void bump64(in i64 *p) { *p += 1i64; }
[[noinline]] static void scale(in f32 *s, in f64 *l) { *s *= 2.0f32; *l *= 2.0; }

[[noinline]] global i32 words(in i32 k) {
    i32 v = k;
    bump32(&v);
    return v;
}
[[noinline]] global i64 widths(in i8 b, in u16 h, in i64 d) {
    i8 x = b;
    u16 y = h;
    i64 z = d;
    bump8(&x);
    bump16(&y);
    bump64(&z);
    return (i64)x + (i64)y + z;
}
[[noinline]] global f64 floats(in f32 s, in f64 l) {
    f32 x = s;
    f64 y = l;
    scale(&x, &y);
    return (f64)x + y;
}
[[noinline]] global i64 constants() {
    i8 b = 7i8;
    u16 h = 300u16;
    i32 w = -5;
    i64 d = -9i64;
    i64 wide = 0x123456789ai64;
    bump8(&b);
    bump16(&h);
    bump32(&w);
    bump64(&d);
    bump64(&wide);
    return (i64)b + (i64)h + (i64)w + d + wide;
}

static i32 plain;
static i64 long_plain;
[[noinline]] global void store() { plain = 11; long_plain = -3i64; }
[[noinline]] global i64 load() { return (i64)plain + long_plain; }

// A constant argument and a constant result need no saved register.
static u32 seen;
[[noinline]] static u32 note(in const u32 *p, in u32 i) { seen = seen * 10u32 + p[i] + i; return seen; }
[[noinline]] global i32 answers(in const u32 *p) {
    note(p, 1u32);
    note(p, 2u32);
    return 1;
}

// A callee that only reads its argument leaves it in place for the next call,
// which one that calls on with another does not.
[[noinline]] static u32 pick(in const u32 *p, in u32 i) { return p[i]; }
[[noinline]] static u32 other(in const u32 *p) { return pick(p + 1, 2u32) * 3u32 + p[0]; }
[[noinline]] global u32 repeated(in const u32 *p) {
    u32 sum = pick(p, 1u32);
    sum += pick(p, 2u32) * 7u32;
    if (sum > 5u32) sum += other(p);
    return sum + pick(p, 0u32);
}

global i32 test_entry() {
    if (words(41) != 42) return 1;
    if (widths(-127i8, 65535u16, 1i64 << 40u32) != (1i64 << 40u32) - 125i64) return 2;
    if (floats(1.5f32, -0.25) != 2.5) return 3;
    if (constants() != 8i64 + 301i64 - 4i64 - 8i64 + 0x123456789bi64) return 4;
    store();
    if (load() != 8i64) return 5;
    const u32 list[4] = { 4u32, 5u32, 6u32, 7u32 };
    if (answers(list) != 1 || seen != 68u32) return 6;
    if (repeated(list) != 5u32 + 42u32 + 25u32 + 4u32) return 7;
    return 0;
}
