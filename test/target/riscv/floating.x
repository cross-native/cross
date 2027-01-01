// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct mixed [[packed]] { u8 tag; f64 value; };
struct pair { f32 x; f32 y; };
global volatile f32 x = 1.25f32;
global volatile f64 y = -3.75;
global volatile u32 large = 0xffffff00u32;

[[noinline]] global f32 multiply_add(f32 a, f32 b, f32 c) { return a * b + c; }
[[noinline]] global f64 convert(u32 a, f32 b) { return (f64)a + (f64)b; }
[[noinline]] global f32 positive(f32 a) { return a < 0.0f32 ? -a : a + 1.5f32; }

[[noinline]] global struct mixed bump(struct mixed p) {
    p.tag += 1;
    p.value += 1.25;
    return p;
}

[[noinline]] global struct pair overflow(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f, f32 g,
                                         struct pair p, f32 h) {
    p.x += a + b + c + d;
    p.y += e + f + g + h;
    return p;
}

global i32 test_main() {
    f32 a = x;
    f64 b = y;
    if ((i32)b != -3 || (u32)(-b) != 3 || (i64)b != -3i64) return 1;
    if (convert(large, a) != 4294967041.25) return 2;
    if (multiply_add(a, (f32)b, 2.0f32) != -2.6875f32) return 3;
    if (positive(a) != 2.75f32 || positive((f32)b) != 3.75f32) return 4;
    struct mixed m = {7, b};
    struct mixed changed = bump(m);
    if (changed.tag != 8 || changed.value != -2.5) return 5;
    struct pair p = {a, a};
    struct pair q = overflow(a, a, a, a, a, a, a, p, 2.0f32);
    if (q.x != 6.25f32 || q.y != 7.0f32) return 6;
    return (u64)convert(large, a) != 4294967041u64;
}
union bits { u32 raw; f32 real; };
global f32 load_real(u32 *p) { union bits b; b.raw = *p; return b.real; }
global void store_real(u32 *p, f32 v) { union bits b; b.real = v; *p = b.raw; }
