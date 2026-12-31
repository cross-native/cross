// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Lanes keep their type: no operator promotes them, a scalar takes it, and a
// result that does not fit keeps its low bits. The same holds while the
// compiler evaluates.
typedef u8 u8x4 [[ext_vector_type(4)]];
typedef i8 i8x4 [[ext_vector_type(4)]];
typedef u16 u16x4 [[ext_vector_type(4)]];
typedef i16 i16x4 [[ext_vector_type(4)]];
typedef f32 f32x4 [[ext_vector_type(4)]];

typedef struct { u8x4 a, b; i8x4 s, t; u16x4 h; i16x4 w; f32x4 f; } Inputs;
typedef struct { i32 lane[36][4]; } Results;

static const Inputs inputs = {
    { 200, 7, 255, 0 }, { 100, 9, 255, 3 }, { 127, -128, -7, 100 }, { 1, -1, 2, 100 },
    { 65535, 300, 2, 40000 }, { -32768, 300, -5, 1000 }, { 0.5f32, 1, -2, 1000 } };

$::static_assert(sizeof(inputs.a + inputs.b) == 4 && sizeof(-inputs.a) == 4 && sizeof(inputs.a << 1) == 4, "bytes");
$::static_assert(sizeof(inputs.a > inputs.b) == 4 && sizeof(1 - inputs.a) == 4 && sizeof(inputs.h * 3) == 8, "scalars");
$::static_assert(sizeof(inputs.a + inputs.w) == 8 && sizeof(inputs.s + inputs.a) == 4 && sizeof(inputs.a + inputs.f) == 16, "two vectors");

// What an expression gives a generic function.
static uptr lanes_size<T>(T value) { return sizeof(value); }
$::static_assert(lanes_size(inputs.a + inputs.b) == 4 && lanes_size(1 << (inputs.a & 7)) == 4 && lanes_size(inputs.a + inputs.w) == 8, "generic");

#define ROW(n, type, value) { const type r = value; for (u32 i = 0; i < 4; ++i) result.lane[n][i] = (i32)r[i]; }

[[noinline]] static Results compute(Inputs v) {
    const u8x4 a = v.a, b = v.b;
    const i8x4 s = v.s, t = v.t;
    const u16x4 h = v.h;
    const i16x4 w = v.w;
    Results result = {};
    ROW(0, u8x4, a + b)
    ROW(1, u8x4, (a + b) >> 1)
    ROW(2, u8x4, a - b)
    ROW(3, u8x4, a * b)
    ROW(4, u8x4, a / b)
    ROW(5, u8x4, a % b)
    ROW(6, i8x4, s + t)
    ROW(7, i8x4, (s + t) >> 1)
    ROW(8, i8x4, s * t)
    ROW(9, i8x4, s / t)
    ROW(10, i8x4, s % t)
    ROW(11, i8x4, s << 3)
    ROW(12, u16x4, h * h)
    ROW(13, u16x4, h + 40000)
    ROW(14, i16x4, w * w)
    ROW(15, i16x4, w / -1)
    ROW(16, u8x4, a + 255)
    ROW(17, u8x4, a + -1)
    ROW(18, u8x4, 1 - a)
    ROW(19, u8x4, 2 << (b & 7))
    ROW(20, u8x4, -a)
    ROW(21, i8x4, -s)
    ROW(22, u8x4, ~a)
    ROW(23, i8x4, !a)
    ROW(24, i8x4, a > 100)
    ROW(25, i8x4, s < t)
    ROW(26, i16x4, a + w)
    ROW(27, u8x4, s + a)
    ROW(28, f32x4, a + v.f)
    ROW(29, f32x4, v.f * 2.0)
    ROW(30, i8x4, s ^ 0x80)
    u8x4 c = a;
    c += b;
    c <<= 1;
    c /= 3;
    ROW(31, u8x4, c)
    i8x4 d = s;
    d *= 3;
    d -= t;
    d %= 5;
    ROW(32, i8x4, d)
    return result;
}

static const Results evaluated = compute(inputs);

static const i32 expected[33][4] = {
    { 44, 16, 254, 3 }, { 22, 8, 127, 1 }, { 100, 254, 0, 253 }, { 32, 63, 1, 0 }, { 2, 0, 1, 0 }, { 0, 7, 0, 0 },
    { -128, 127, -5, -56 }, { -64, 63, -3, -28 }, { 127, -128, -14, 16 }, { 127, -128, -3, 1 }, { 0, 0, -1, 0 }, { -8, 0, -56, 32 },
    { 1, 24464, 4, 4096 }, { 39999, 40300, 40002, 14464 }, { 0, 24464, 25, 16960 }, { -32768, -300, 5, -1000 },
    { 199, 6, 254, 255 }, { 199, 6, 254, 255 }, { 57, 250, 2, 1 }, { 32, 4, 0, 16 },
    { 56, 249, 1, 0 }, { -127, -128, 7, -100 }, { 55, 248, 0, 255 }, { 0, 0, 0, -1 }, { -1, 0, -1, 0 }, { 0, -1, -1, 0 },
    { -32568, 307, 250, 1000 }, { 71, 135, 248, 100 }, { 200, 8, 253, 1000 }, { 1, 2, -4, 2000 }, { -1, 0, 121, -28 },
    { 29, 10, 84, 2 }, { 4, -2, -3, -1 } };

static volatile Inputs source;

global i32 test_main() {
    source = inputs;
    const Results computed = compute(source);
    for (i32 row = 0; row < 33; ++row)
        for (i32 i = 0; i < 4; ++i) {
            if (evaluated.lane[row][i] != expected[row][i]) return 1 + row;
            if (computed.lane[row][i] != expected[row][i]) return 101 + row;
        }
    return 0;
}

global i32 test_entry() { return test_main(); }
