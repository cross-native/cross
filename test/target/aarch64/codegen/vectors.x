// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Advanced SIMD operators on 64- and 128-bit vectors, each in a function
// of its own that reads its lanes at run time: integer arithmetic, logic,
// shifts by constants and by lanes, division and remainder a lane at a
// time, comparisons into masks, and floating arithmetic and comparisons.
// Binary operators promote 8- and 16-bit lanes to 32 bits, so only vectors
// of up to four such lanes take them here. Each lane's expected value was
// computed independently of Cross. test_main returns 0, or the number of
// the failed check.

typedef u8 u8x16 [[vector_size(16)]];
typedef i8 i8x16 [[vector_size(16)]];
typedef u16 u16x8 [[vector_size(16)]];
typedef i16 i16x8 [[vector_size(16)]];
typedef u32 u32x4 [[vector_size(16)]];
typedef i32 i32x4 [[vector_size(16)]];
typedef u64 u64x2 [[vector_size(16)]];
typedef i64 i64x2 [[vector_size(16)]];
typedef u8 u8x8 [[vector_size(8)]];
typedef i8 i8x8 [[vector_size(8)]];
typedef i16 i16x4 [[vector_size(8)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef i32 i32x2 [[vector_size(8)]];
typedef i64 i64x1 [[vector_size(8)]];
typedef f32 f32x4 [[vector_size(16)]];
typedef f64 f64x2 [[vector_size(16)]];
typedef f32 f32x2 [[vector_size(8)]];

union f32_view { f32 value; u32 bits; };
union f64_view { f64 value; u64 bits; };
static u32 f32_bits(in f32 value) { union f32_view view; view.value = value; return view.bits; }
static u64 f64_bits(in f64 value) { union f64_view view; view.value = value; return view.bits; }

volatile u8 in_u8x16_a[16] = {0u8, 1u8, 255u8, 128u8, 127u8, 200u8, 3u8, 77u8, 254u8, 16u8, 99u8, 5u8, 250u8, 64u8, 31u8, 180u8};
volatile i8 in_i8x16_a[16] = {(i8)0u8, (i8)1u8, (i8)255u8, (i8)128u8, (i8)127u8, (i8)156u8, (i8)3u8, (i8)77u8, (i8)254u8, (i8)16u8, (i8)157u8, (i8)5u8, (i8)250u8, (i8)64u8, (i8)225u8, (i8)100u8};
volatile u16 in_u16x8_a[8] = {0u16, 1u16, 65535u16, 32768u16, 32767u16, 40000u16, 3u16, 1234u16};
volatile i16 in_i16x8_a[8] = {(i16)0u16, (i16)1u16, (i16)65535u16, (i16)32768u16, (i16)32767u16, (i16)45536u16, (i16)3u16, (i16)1234u16};
volatile u32 in_u32x4_a[4] = {0u32, 1u32, 4294967295u32, 2147483648u32};
volatile u32 in_u32x4_b[4] = {7u32, 4294967295u32, 3u32, 2u32};
volatile u32 div_u32x4[4] = {7u32, 4294967295u32, 3u32, 2u32};
volatile i32 in_i32x4_a[4] = {(i32)0u32, (i32)4294967295u32, (i32)2147483647u32, (i32)2147483648u32};
volatile i32 in_i32x4_b[4] = {(i32)7u32, (i32)4294967287u32, (i32)4294967295u32, (i32)3u32};
volatile i32 div_i32x4[4] = {(i32)7u32, (i32)4294967287u32, (i32)3u32, (i32)3u32};
volatile u64 in_u64x2_a[2] = {1u64, 18446744073709551615u64};
volatile u64 in_u64x2_b[2] = {3u64, 18446744073709551615u64};
volatile u64 div_u64x2[2] = {3u64, 18446744073709551615u64};
volatile i64 in_i64x2_a[2] = {(i64)18446744073709551615u64, (i64)9223372036854775807u64};
volatile i64 in_i64x2_b[2] = {(i64)18446744073709551607u64, (i64)2u64};
volatile i64 div_i64x2[2] = {(i64)18446744073709551607u64, (i64)2u64};
volatile u8 in_u8x8_a[8] = {0u8, 1u8, 255u8, 128u8, 127u8, 200u8, 3u8, 77u8};
volatile i16 in_i16x4_a[4] = {(i16)0u16, (i16)1u16, (i16)65535u16, (i16)32768u16};
volatile i16 in_i16x4_b[4] = {(i16)7u16, (i16)65527u16, (i16)1u16, (i16)65535u16};
volatile i16 div_i16x4[4] = {(i16)7u16, (i16)65527u16, (i16)1u16, (i16)3u16};
volatile u32 in_u32x2_a[2] = {0u32, 1u32};
volatile u32 in_u32x2_b[2] = {7u32, 4294967295u32};
volatile u32 div_u32x2[2] = {7u32, 4294967295u32};
volatile i32 in_i32x2_a[2] = {(i32)0u32, (i32)4294967295u32};
volatile i32 in_i32x2_b[2] = {(i32)7u32, (i32)4294967287u32};
volatile i32 div_i32x2[2] = {(i32)7u32, (i32)4294967287u32};
volatile f32 in_f32x4_a[4] = {1.5f32, -2.25f32, 0.0f32, 1048576.0f32};
volatile f32 in_f32x4_b[4] = {0.5f32, 4.0f32, -0.0f32, 2.0f32};
volatile f64 in_f64x2_a[2] = {3.0f64, -0.5f64};
volatile f64 in_f64x2_b[2] = {2.0f64, 8.0f64};
volatile f32 in_f32x2_a[2] = {1.5f32, -2.25f32};
volatile f32 in_f32x2_b[2] = {0.5f32, 4.0f32};

[[noinline]] static u8x16 load_u8x16_a() {
    u8x16 v;
    v[0] = in_u8x16_a[0];
    v[1] = in_u8x16_a[1];
    v[2] = in_u8x16_a[2];
    v[3] = in_u8x16_a[3];
    v[4] = in_u8x16_a[4];
    v[5] = in_u8x16_a[5];
    v[6] = in_u8x16_a[6];
    v[7] = in_u8x16_a[7];
    v[8] = in_u8x16_a[8];
    v[9] = in_u8x16_a[9];
    v[10] = in_u8x16_a[10];
    v[11] = in_u8x16_a[11];
    v[12] = in_u8x16_a[12];
    v[13] = in_u8x16_a[13];
    v[14] = in_u8x16_a[14];
    v[15] = in_u8x16_a[15];
    return v;
}
[[noinline]] static u8x16 op1(in u8x16 a) {
    return ~a;
}
[[noinline]] static u8x16 op2(in u8x16 a) {
    return -a;
}
[[noinline]] static u8x16 op3(in u8x16 a) {
    return a << 1;
}
[[noinline]] static u8x16 op4(in u8x16 a) {
    return a >> 1;
}
[[noinline]] static u8x16 op5(in u8x16 a) {
    return a << 4;
}
[[noinline]] static u8x16 op6(in u8x16 a) {
    return a >> 4;
}
[[noinline]] static u8x16 op7(in u8x16 a) {
    return a << 7;
}
[[noinline]] static u8x16 op8(in u8x16 a) {
    return a >> 7;
}
[[noinline]] static i8x16 op9(in u8x16 a) {
    return !a;
}
[[noinline]] static i8x16 load_i8x16_a() {
    i8x16 v;
    v[0] = in_i8x16_a[0];
    v[1] = in_i8x16_a[1];
    v[2] = in_i8x16_a[2];
    v[3] = in_i8x16_a[3];
    v[4] = in_i8x16_a[4];
    v[5] = in_i8x16_a[5];
    v[6] = in_i8x16_a[6];
    v[7] = in_i8x16_a[7];
    v[8] = in_i8x16_a[8];
    v[9] = in_i8x16_a[9];
    v[10] = in_i8x16_a[10];
    v[11] = in_i8x16_a[11];
    v[12] = in_i8x16_a[12];
    v[13] = in_i8x16_a[13];
    v[14] = in_i8x16_a[14];
    v[15] = in_i8x16_a[15];
    return v;
}
[[noinline]] static i8x16 op10(in i8x16 a) {
    return ~a;
}
[[noinline]] static i8x16 op11(in i8x16 a) {
    return -a;
}
[[noinline]] static i8x16 op12(in i8x16 a) {
    return a << 1;
}
[[noinline]] static i8x16 op13(in i8x16 a) {
    return a >> 1;
}
[[noinline]] static i8x16 op14(in i8x16 a) {
    return a << 4;
}
[[noinline]] static i8x16 op15(in i8x16 a) {
    return a >> 4;
}
[[noinline]] static i8x16 op16(in i8x16 a) {
    return a << 7;
}
[[noinline]] static i8x16 op17(in i8x16 a) {
    return a >> 7;
}
[[noinline]] static i8x16 op18(in i8x16 a) {
    return !a;
}
[[noinline]] static u16x8 load_u16x8_a() {
    u16x8 v;
    v[0] = in_u16x8_a[0];
    v[1] = in_u16x8_a[1];
    v[2] = in_u16x8_a[2];
    v[3] = in_u16x8_a[3];
    v[4] = in_u16x8_a[4];
    v[5] = in_u16x8_a[5];
    v[6] = in_u16x8_a[6];
    v[7] = in_u16x8_a[7];
    return v;
}
[[noinline]] static u16x8 op19(in u16x8 a) {
    return ~a;
}
[[noinline]] static u16x8 op20(in u16x8 a) {
    return -a;
}
[[noinline]] static u16x8 op21(in u16x8 a) {
    return a << 1;
}
[[noinline]] static u16x8 op22(in u16x8 a) {
    return a >> 1;
}
[[noinline]] static u16x8 op23(in u16x8 a) {
    return a << 8;
}
[[noinline]] static u16x8 op24(in u16x8 a) {
    return a >> 8;
}
[[noinline]] static u16x8 op25(in u16x8 a) {
    return a << 15;
}
[[noinline]] static u16x8 op26(in u16x8 a) {
    return a >> 15;
}
[[noinline]] static i16x8 op27(in u16x8 a) {
    return !a;
}
[[noinline]] static i16x8 load_i16x8_a() {
    i16x8 v;
    v[0] = in_i16x8_a[0];
    v[1] = in_i16x8_a[1];
    v[2] = in_i16x8_a[2];
    v[3] = in_i16x8_a[3];
    v[4] = in_i16x8_a[4];
    v[5] = in_i16x8_a[5];
    v[6] = in_i16x8_a[6];
    v[7] = in_i16x8_a[7];
    return v;
}
[[noinline]] static i16x8 op28(in i16x8 a) {
    return ~a;
}
[[noinline]] static i16x8 op29(in i16x8 a) {
    return -a;
}
[[noinline]] static i16x8 op30(in i16x8 a) {
    return a << 1;
}
[[noinline]] static i16x8 op31(in i16x8 a) {
    return a >> 1;
}
[[noinline]] static i16x8 op32(in i16x8 a) {
    return a << 8;
}
[[noinline]] static i16x8 op33(in i16x8 a) {
    return a >> 8;
}
[[noinline]] static i16x8 op34(in i16x8 a) {
    return a << 15;
}
[[noinline]] static i16x8 op35(in i16x8 a) {
    return a >> 15;
}
[[noinline]] static i16x8 op36(in i16x8 a) {
    return !a;
}
[[noinline]] static u32x4 load_u32x4_a() {
    u32x4 v;
    v[0] = in_u32x4_a[0];
    v[1] = in_u32x4_a[1];
    v[2] = in_u32x4_a[2];
    v[3] = in_u32x4_a[3];
    return v;
}
[[noinline]] static u32x4 op37(in u32x4 a) {
    return ~a;
}
[[noinline]] static u32x4 op38(in u32x4 a) {
    return -a;
}
[[noinline]] static u32x4 op39(in u32x4 a) {
    return a << 1;
}
[[noinline]] static u32x4 op40(in u32x4 a) {
    return a >> 1;
}
[[noinline]] static u32x4 op41(in u32x4 a) {
    return a << 16;
}
[[noinline]] static u32x4 op42(in u32x4 a) {
    return a >> 16;
}
[[noinline]] static u32x4 op43(in u32x4 a) {
    return a << 31;
}
[[noinline]] static u32x4 op44(in u32x4 a) {
    return a >> 31;
}
[[noinline]] static i32x4 op45(in u32x4 a) {
    return !a;
}
[[noinline]] static u32x4 load_u32x4_b() {
    u32x4 v;
    v[0] = in_u32x4_b[0];
    v[1] = in_u32x4_b[1];
    v[2] = in_u32x4_b[2];
    v[3] = in_u32x4_b[3];
    return v;
}
[[noinline]] static u32x4 op46(in u32x4 a, in u32x4 b) {
    return a + b;
}
[[noinline]] static u32x4 op47(in u32x4 a, in u32x4 b) {
    return a - b;
}
[[noinline]] static u32x4 op48(in u32x4 a, in u32x4 b) {
    return a * b;
}
[[noinline]] static u32x4 op49(in u32x4 a, in u32x4 b) {
    return a & b;
}
[[noinline]] static u32x4 op50(in u32x4 a, in u32x4 b) {
    return a | b;
}
[[noinline]] static u32x4 op51(in u32x4 a, in u32x4 b) {
    return a ^ b;
}
[[noinline]] static u32x4 op52(in u32x4 a, in u32x4 b) {
    return a & ~b;
}
[[noinline]] static u32x4 op53(in u32x4 a, in u32x4 b) {
    return a | ~b;
}
[[noinline]] static u32x4 op54(in u32x4 a, in u32x4 b) {
    return a << (b & 31);
}
[[noinline]] static u32x4 op55(in u32x4 a, in u32x4 b) {
    return a >> (b & 31);
}
[[noinline]] static u32x4 op56(in u32x4 a, in u32x4 b) {
    return a / b;
}
[[noinline]] static u32x4 load_div_u32x4() {
    u32x4 v;
    v[0] = div_u32x4[0];
    v[1] = div_u32x4[1];
    v[2] = div_u32x4[2];
    v[3] = div_u32x4[3];
    return v;
}
[[noinline]] static u32x4 op57(in u32x4 a, in u32x4 b) {
    return a % b;
}
[[noinline]] static i32x4 op58(in u32x4 a, in u32x4 b) {
    return a == b;
}
[[noinline]] static i32x4 op59(in u32x4 a) {
    return a == 0;
}
[[noinline]] static i32x4 op60(in u32x4 a) {
    return 0 == a;
}
[[noinline]] static i32x4 op61(in u32x4 a, in u32x4 b) {
    return a != b;
}
[[noinline]] static i32x4 op62(in u32x4 a) {
    return a != 0;
}
[[noinline]] static i32x4 op63(in u32x4 a) {
    return 0 != a;
}
[[noinline]] static i32x4 op64(in u32x4 a, in u32x4 b) {
    return a < b;
}
[[noinline]] static i32x4 op65(in u32x4 a) {
    return a < 0;
}
[[noinline]] static i32x4 op66(in u32x4 a) {
    return 0 < a;
}
[[noinline]] static i32x4 op67(in u32x4 a, in u32x4 b) {
    return a <= b;
}
[[noinline]] static i32x4 op68(in u32x4 a) {
    return a <= 0;
}
[[noinline]] static i32x4 op69(in u32x4 a) {
    return 0 <= a;
}
[[noinline]] static i32x4 op70(in u32x4 a, in u32x4 b) {
    return a > b;
}
[[noinline]] static i32x4 op71(in u32x4 a) {
    return a > 0;
}
[[noinline]] static i32x4 op72(in u32x4 a) {
    return 0 > a;
}
[[noinline]] static i32x4 op73(in u32x4 a, in u32x4 b) {
    return a >= b;
}
[[noinline]] static i32x4 op74(in u32x4 a) {
    return a >= 0;
}
[[noinline]] static i32x4 op75(in u32x4 a) {
    return 0 >= a;
}
[[noinline]] static i32x4 load_i32x4_a() {
    i32x4 v;
    v[0] = in_i32x4_a[0];
    v[1] = in_i32x4_a[1];
    v[2] = in_i32x4_a[2];
    v[3] = in_i32x4_a[3];
    return v;
}
[[noinline]] static i32x4 op76(in i32x4 a) {
    return ~a;
}
[[noinline]] static i32x4 op77(in i32x4 a) {
    return -a;
}
[[noinline]] static i32x4 op78(in i32x4 a) {
    return a << 1;
}
[[noinline]] static i32x4 op79(in i32x4 a) {
    return a >> 1;
}
[[noinline]] static i32x4 op80(in i32x4 a) {
    return a << 16;
}
[[noinline]] static i32x4 op81(in i32x4 a) {
    return a >> 16;
}
[[noinline]] static i32x4 op82(in i32x4 a) {
    return a << 31;
}
[[noinline]] static i32x4 op83(in i32x4 a) {
    return a >> 31;
}
[[noinline]] static i32x4 op84(in i32x4 a) {
    return !a;
}
[[noinline]] static i32x4 load_i32x4_b() {
    i32x4 v;
    v[0] = in_i32x4_b[0];
    v[1] = in_i32x4_b[1];
    v[2] = in_i32x4_b[2];
    v[3] = in_i32x4_b[3];
    return v;
}
[[noinline]] static i32x4 op85(in i32x4 a, in i32x4 b) {
    return a + b;
}
[[noinline]] static i32x4 op86(in i32x4 a, in i32x4 b) {
    return a - b;
}
[[noinline]] static i32x4 op87(in i32x4 a, in i32x4 b) {
    return a * b;
}
[[noinline]] static i32x4 op88(in i32x4 a, in i32x4 b) {
    return a & b;
}
[[noinline]] static i32x4 op89(in i32x4 a, in i32x4 b) {
    return a | b;
}
[[noinline]] static i32x4 op90(in i32x4 a, in i32x4 b) {
    return a ^ b;
}
[[noinline]] static i32x4 op91(in i32x4 a, in i32x4 b) {
    return a & ~b;
}
[[noinline]] static i32x4 op92(in i32x4 a, in i32x4 b) {
    return a | ~b;
}
[[noinline]] static i32x4 op93(in i32x4 a, in i32x4 b) {
    return a << (b & 31);
}
[[noinline]] static i32x4 op94(in i32x4 a, in i32x4 b) {
    return a >> (b & 31);
}
[[noinline]] static i32x4 op95(in i32x4 a, in i32x4 b) {
    return a / b;
}
[[noinline]] static i32x4 load_div_i32x4() {
    i32x4 v;
    v[0] = div_i32x4[0];
    v[1] = div_i32x4[1];
    v[2] = div_i32x4[2];
    v[3] = div_i32x4[3];
    return v;
}
[[noinline]] static i32x4 op96(in i32x4 a, in i32x4 b) {
    return a % b;
}
[[noinline]] static i32x4 op97(in i32x4 a, in i32x4 b) {
    return a == b;
}
[[noinline]] static i32x4 op98(in i32x4 a) {
    return a == 0;
}
[[noinline]] static i32x4 op99(in i32x4 a) {
    return 0 == a;
}
[[noinline]] static i32x4 op100(in i32x4 a, in i32x4 b) {
    return a != b;
}
[[noinline]] static i32x4 op101(in i32x4 a) {
    return a != 0;
}
[[noinline]] static i32x4 op102(in i32x4 a) {
    return 0 != a;
}
[[noinline]] static i32x4 op103(in i32x4 a, in i32x4 b) {
    return a < b;
}
[[noinline]] static i32x4 op104(in i32x4 a) {
    return a < 0;
}
[[noinline]] static i32x4 op105(in i32x4 a) {
    return 0 < a;
}
[[noinline]] static i32x4 op106(in i32x4 a, in i32x4 b) {
    return a <= b;
}
[[noinline]] static i32x4 op107(in i32x4 a) {
    return a <= 0;
}
[[noinline]] static i32x4 op108(in i32x4 a) {
    return 0 <= a;
}
[[noinline]] static i32x4 op109(in i32x4 a, in i32x4 b) {
    return a > b;
}
[[noinline]] static i32x4 op110(in i32x4 a) {
    return a > 0;
}
[[noinline]] static i32x4 op111(in i32x4 a) {
    return 0 > a;
}
[[noinline]] static i32x4 op112(in i32x4 a, in i32x4 b) {
    return a >= b;
}
[[noinline]] static i32x4 op113(in i32x4 a) {
    return a >= 0;
}
[[noinline]] static i32x4 op114(in i32x4 a) {
    return 0 >= a;
}
[[noinline]] static u64x2 load_u64x2_a() {
    u64x2 v;
    v[0] = in_u64x2_a[0];
    v[1] = in_u64x2_a[1];
    return v;
}
[[noinline]] static u64x2 op115(in u64x2 a) {
    return ~a;
}
[[noinline]] static u64x2 op116(in u64x2 a) {
    return -a;
}
[[noinline]] static u64x2 op117(in u64x2 a) {
    return a << 1;
}
[[noinline]] static u64x2 op118(in u64x2 a) {
    return a >> 1;
}
[[noinline]] static u64x2 op119(in u64x2 a) {
    return a << 32;
}
[[noinline]] static u64x2 op120(in u64x2 a) {
    return a >> 32;
}
[[noinline]] static u64x2 op121(in u64x2 a) {
    return a << 63;
}
[[noinline]] static u64x2 op122(in u64x2 a) {
    return a >> 63;
}
[[noinline]] static i64x2 op123(in u64x2 a) {
    return !a;
}
[[noinline]] static u64x2 load_u64x2_b() {
    u64x2 v;
    v[0] = in_u64x2_b[0];
    v[1] = in_u64x2_b[1];
    return v;
}
[[noinline]] static u64x2 op124(in u64x2 a, in u64x2 b) {
    return a + b;
}
[[noinline]] static u64x2 op125(in u64x2 a, in u64x2 b) {
    return a - b;
}
[[noinline]] static u64x2 op126(in u64x2 a, in u64x2 b) {
    return a * b;
}
[[noinline]] static u64x2 op127(in u64x2 a, in u64x2 b) {
    return a & b;
}
[[noinline]] static u64x2 op128(in u64x2 a, in u64x2 b) {
    return a | b;
}
[[noinline]] static u64x2 op129(in u64x2 a, in u64x2 b) {
    return a ^ b;
}
[[noinline]] static u64x2 op130(in u64x2 a, in u64x2 b) {
    return a & ~b;
}
[[noinline]] static u64x2 op131(in u64x2 a, in u64x2 b) {
    return a | ~b;
}
[[noinline]] static u64x2 op132(in u64x2 a, in u64x2 b) {
    return a << (b & 63);
}
[[noinline]] static u64x2 op133(in u64x2 a, in u64x2 b) {
    return a >> (b & 63);
}
[[noinline]] static u64x2 op134(in u64x2 a, in u64x2 b) {
    return a / b;
}
[[noinline]] static u64x2 load_div_u64x2() {
    u64x2 v;
    v[0] = div_u64x2[0];
    v[1] = div_u64x2[1];
    return v;
}
[[noinline]] static u64x2 op135(in u64x2 a, in u64x2 b) {
    return a % b;
}
[[noinline]] static i64x2 op136(in u64x2 a, in u64x2 b) {
    return a == b;
}
[[noinline]] static i64x2 op137(in u64x2 a) {
    return a == 0;
}
[[noinline]] static i64x2 op138(in u64x2 a) {
    return 0 == a;
}
[[noinline]] static i64x2 op139(in u64x2 a, in u64x2 b) {
    return a != b;
}
[[noinline]] static i64x2 op140(in u64x2 a) {
    return a != 0;
}
[[noinline]] static i64x2 op141(in u64x2 a) {
    return 0 != a;
}
[[noinline]] static i64x2 op142(in u64x2 a, in u64x2 b) {
    return a < b;
}
[[noinline]] static i64x2 op143(in u64x2 a) {
    return a < 0;
}
[[noinline]] static i64x2 op144(in u64x2 a) {
    return 0 < a;
}
[[noinline]] static i64x2 op145(in u64x2 a, in u64x2 b) {
    return a <= b;
}
[[noinline]] static i64x2 op146(in u64x2 a) {
    return a <= 0;
}
[[noinline]] static i64x2 op147(in u64x2 a) {
    return 0 <= a;
}
[[noinline]] static i64x2 op148(in u64x2 a, in u64x2 b) {
    return a > b;
}
[[noinline]] static i64x2 op149(in u64x2 a) {
    return a > 0;
}
[[noinline]] static i64x2 op150(in u64x2 a) {
    return 0 > a;
}
[[noinline]] static i64x2 op151(in u64x2 a, in u64x2 b) {
    return a >= b;
}
[[noinline]] static i64x2 op152(in u64x2 a) {
    return a >= 0;
}
[[noinline]] static i64x2 op153(in u64x2 a) {
    return 0 >= a;
}
[[noinline]] static i64x2 load_i64x2_a() {
    i64x2 v;
    v[0] = in_i64x2_a[0];
    v[1] = in_i64x2_a[1];
    return v;
}
[[noinline]] static i64x2 op154(in i64x2 a) {
    return ~a;
}
[[noinline]] static i64x2 op155(in i64x2 a) {
    return -a;
}
[[noinline]] static i64x2 op156(in i64x2 a) {
    return a << 1;
}
[[noinline]] static i64x2 op157(in i64x2 a) {
    return a >> 1;
}
[[noinline]] static i64x2 op158(in i64x2 a) {
    return a << 32;
}
[[noinline]] static i64x2 op159(in i64x2 a) {
    return a >> 32;
}
[[noinline]] static i64x2 op160(in i64x2 a) {
    return a << 63;
}
[[noinline]] static i64x2 op161(in i64x2 a) {
    return a >> 63;
}
[[noinline]] static i64x2 op162(in i64x2 a) {
    return !a;
}
[[noinline]] static i64x2 load_i64x2_b() {
    i64x2 v;
    v[0] = in_i64x2_b[0];
    v[1] = in_i64x2_b[1];
    return v;
}
[[noinline]] static i64x2 op163(in i64x2 a, in i64x2 b) {
    return a + b;
}
[[noinline]] static i64x2 op164(in i64x2 a, in i64x2 b) {
    return a - b;
}
[[noinline]] static i64x2 op165(in i64x2 a, in i64x2 b) {
    return a * b;
}
[[noinline]] static i64x2 op166(in i64x2 a, in i64x2 b) {
    return a & b;
}
[[noinline]] static i64x2 op167(in i64x2 a, in i64x2 b) {
    return a | b;
}
[[noinline]] static i64x2 op168(in i64x2 a, in i64x2 b) {
    return a ^ b;
}
[[noinline]] static i64x2 op169(in i64x2 a, in i64x2 b) {
    return a & ~b;
}
[[noinline]] static i64x2 op170(in i64x2 a, in i64x2 b) {
    return a | ~b;
}
[[noinline]] static i64x2 op171(in i64x2 a, in i64x2 b) {
    return a << (b & 63);
}
[[noinline]] static i64x2 op172(in i64x2 a, in i64x2 b) {
    return a >> (b & 63);
}
[[noinline]] static i64x2 op173(in i64x2 a, in i64x2 b) {
    return a / b;
}
[[noinline]] static i64x2 load_div_i64x2() {
    i64x2 v;
    v[0] = div_i64x2[0];
    v[1] = div_i64x2[1];
    return v;
}
[[noinline]] static i64x2 op174(in i64x2 a, in i64x2 b) {
    return a % b;
}
[[noinline]] static i64x2 op175(in i64x2 a, in i64x2 b) {
    return a == b;
}
[[noinline]] static i64x2 op176(in i64x2 a) {
    return a == 0;
}
[[noinline]] static i64x2 op177(in i64x2 a) {
    return 0 == a;
}
[[noinline]] static i64x2 op178(in i64x2 a, in i64x2 b) {
    return a != b;
}
[[noinline]] static i64x2 op179(in i64x2 a) {
    return a != 0;
}
[[noinline]] static i64x2 op180(in i64x2 a) {
    return 0 != a;
}
[[noinline]] static i64x2 op181(in i64x2 a, in i64x2 b) {
    return a < b;
}
[[noinline]] static i64x2 op182(in i64x2 a) {
    return a < 0;
}
[[noinline]] static i64x2 op183(in i64x2 a) {
    return 0 < a;
}
[[noinline]] static i64x2 op184(in i64x2 a, in i64x2 b) {
    return a <= b;
}
[[noinline]] static i64x2 op185(in i64x2 a) {
    return a <= 0;
}
[[noinline]] static i64x2 op186(in i64x2 a) {
    return 0 <= a;
}
[[noinline]] static i64x2 op187(in i64x2 a, in i64x2 b) {
    return a > b;
}
[[noinline]] static i64x2 op188(in i64x2 a) {
    return a > 0;
}
[[noinline]] static i64x2 op189(in i64x2 a) {
    return 0 > a;
}
[[noinline]] static i64x2 op190(in i64x2 a, in i64x2 b) {
    return a >= b;
}
[[noinline]] static i64x2 op191(in i64x2 a) {
    return a >= 0;
}
[[noinline]] static i64x2 op192(in i64x2 a) {
    return 0 >= a;
}
[[noinline]] static u8x8 load_u8x8_a() {
    u8x8 v;
    v[0] = in_u8x8_a[0];
    v[1] = in_u8x8_a[1];
    v[2] = in_u8x8_a[2];
    v[3] = in_u8x8_a[3];
    v[4] = in_u8x8_a[4];
    v[5] = in_u8x8_a[5];
    v[6] = in_u8x8_a[6];
    v[7] = in_u8x8_a[7];
    return v;
}
[[noinline]] static u8x8 op193(in u8x8 a) {
    return ~a;
}
[[noinline]] static u8x8 op194(in u8x8 a) {
    return -a;
}
[[noinline]] static u8x8 op195(in u8x8 a) {
    return a << 1;
}
[[noinline]] static u8x8 op196(in u8x8 a) {
    return a >> 1;
}
[[noinline]] static u8x8 op197(in u8x8 a) {
    return a << 4;
}
[[noinline]] static u8x8 op198(in u8x8 a) {
    return a >> 4;
}
[[noinline]] static u8x8 op199(in u8x8 a) {
    return a << 7;
}
[[noinline]] static u8x8 op200(in u8x8 a) {
    return a >> 7;
}
[[noinline]] static i8x8 op201(in u8x8 a) {
    return !a;
}
[[noinline]] static i16x4 load_i16x4_a() {
    i16x4 v;
    v[0] = in_i16x4_a[0];
    v[1] = in_i16x4_a[1];
    v[2] = in_i16x4_a[2];
    v[3] = in_i16x4_a[3];
    return v;
}
[[noinline]] static i16x4 op202(in i16x4 a) {
    return ~a;
}
[[noinline]] static i16x4 op203(in i16x4 a) {
    return -a;
}
[[noinline]] static i16x4 op204(in i16x4 a) {
    return a << 1;
}
[[noinline]] static i16x4 op205(in i16x4 a) {
    return a >> 1;
}
[[noinline]] static i16x4 op206(in i16x4 a) {
    return a << 8;
}
[[noinline]] static i16x4 op207(in i16x4 a) {
    return a >> 8;
}
[[noinline]] static i16x4 op208(in i16x4 a) {
    return a << 15;
}
[[noinline]] static i16x4 op209(in i16x4 a) {
    return a >> 15;
}
[[noinline]] static i16x4 op210(in i16x4 a) {
    return !a;
}
[[noinline]] static i16x4 load_i16x4_b() {
    i16x4 v;
    v[0] = in_i16x4_b[0];
    v[1] = in_i16x4_b[1];
    v[2] = in_i16x4_b[2];
    v[3] = in_i16x4_b[3];
    return v;
}
[[noinline]] static i16x4 op211(in i16x4 a, in i16x4 b) {
    return a + b;
}
[[noinline]] static i16x4 op212(in i16x4 a, in i16x4 b) {
    return a - b;
}
[[noinline]] static i16x4 op213(in i16x4 a, in i16x4 b) {
    return a * b;
}
[[noinline]] static i16x4 op214(in i16x4 a, in i16x4 b) {
    return a & b;
}
[[noinline]] static i16x4 op215(in i16x4 a, in i16x4 b) {
    return a | b;
}
[[noinline]] static i16x4 op216(in i16x4 a, in i16x4 b) {
    return a ^ b;
}
[[noinline]] static i16x4 op217(in i16x4 a, in i16x4 b) {
    return a & ~b;
}
[[noinline]] static i16x4 op218(in i16x4 a, in i16x4 b) {
    return a | ~b;
}
[[noinline]] static i16x4 op219(in i16x4 a, in i16x4 b) {
    return a << (b & 15);
}
[[noinline]] static i16x4 op220(in i16x4 a, in i16x4 b) {
    return a >> (b & 15);
}
[[noinline]] static i16x4 op221(in i16x4 a, in i16x4 b) {
    return a / b;
}
[[noinline]] static i16x4 load_div_i16x4() {
    i16x4 v;
    v[0] = div_i16x4[0];
    v[1] = div_i16x4[1];
    v[2] = div_i16x4[2];
    v[3] = div_i16x4[3];
    return v;
}
[[noinline]] static i16x4 op222(in i16x4 a, in i16x4 b) {
    return a % b;
}
[[noinline]] static i16x4 op223(in i16x4 a, in i16x4 b) {
    return a == b;
}
[[noinline]] static i16x4 op224(in i16x4 a) {
    return a == 0;
}
[[noinline]] static i16x4 op225(in i16x4 a) {
    return 0 == a;
}
[[noinline]] static i16x4 op226(in i16x4 a, in i16x4 b) {
    return a != b;
}
[[noinline]] static i16x4 op227(in i16x4 a) {
    return a != 0;
}
[[noinline]] static i16x4 op228(in i16x4 a) {
    return 0 != a;
}
[[noinline]] static i16x4 op229(in i16x4 a, in i16x4 b) {
    return a < b;
}
[[noinline]] static i16x4 op230(in i16x4 a) {
    return a < 0;
}
[[noinline]] static i16x4 op231(in i16x4 a) {
    return 0 < a;
}
[[noinline]] static i16x4 op232(in i16x4 a, in i16x4 b) {
    return a <= b;
}
[[noinline]] static i16x4 op233(in i16x4 a) {
    return a <= 0;
}
[[noinline]] static i16x4 op234(in i16x4 a) {
    return 0 <= a;
}
[[noinline]] static i16x4 op235(in i16x4 a, in i16x4 b) {
    return a > b;
}
[[noinline]] static i16x4 op236(in i16x4 a) {
    return a > 0;
}
[[noinline]] static i16x4 op237(in i16x4 a) {
    return 0 > a;
}
[[noinline]] static i16x4 op238(in i16x4 a, in i16x4 b) {
    return a >= b;
}
[[noinline]] static i16x4 op239(in i16x4 a) {
    return a >= 0;
}
[[noinline]] static i16x4 op240(in i16x4 a) {
    return 0 >= a;
}
[[noinline]] static u32x2 load_u32x2_a() {
    u32x2 v;
    v[0] = in_u32x2_a[0];
    v[1] = in_u32x2_a[1];
    return v;
}
[[noinline]] static u32x2 op241(in u32x2 a) {
    return ~a;
}
[[noinline]] static u32x2 op242(in u32x2 a) {
    return -a;
}
[[noinline]] static u32x2 op243(in u32x2 a) {
    return a << 1;
}
[[noinline]] static u32x2 op244(in u32x2 a) {
    return a >> 1;
}
[[noinline]] static u32x2 op245(in u32x2 a) {
    return a << 16;
}
[[noinline]] static u32x2 op246(in u32x2 a) {
    return a >> 16;
}
[[noinline]] static u32x2 op247(in u32x2 a) {
    return a << 31;
}
[[noinline]] static u32x2 op248(in u32x2 a) {
    return a >> 31;
}
[[noinline]] static i32x2 op249(in u32x2 a) {
    return !a;
}
[[noinline]] static u32x2 load_u32x2_b() {
    u32x2 v;
    v[0] = in_u32x2_b[0];
    v[1] = in_u32x2_b[1];
    return v;
}
[[noinline]] static u32x2 op250(in u32x2 a, in u32x2 b) {
    return a + b;
}
[[noinline]] static u32x2 op251(in u32x2 a, in u32x2 b) {
    return a - b;
}
[[noinline]] static u32x2 op252(in u32x2 a, in u32x2 b) {
    return a * b;
}
[[noinline]] static u32x2 op253(in u32x2 a, in u32x2 b) {
    return a & b;
}
[[noinline]] static u32x2 op254(in u32x2 a, in u32x2 b) {
    return a | b;
}
[[noinline]] static u32x2 op255(in u32x2 a, in u32x2 b) {
    return a ^ b;
}
[[noinline]] static u32x2 op256(in u32x2 a, in u32x2 b) {
    return a & ~b;
}
[[noinline]] static u32x2 op257(in u32x2 a, in u32x2 b) {
    return a | ~b;
}
[[noinline]] static u32x2 op258(in u32x2 a, in u32x2 b) {
    return a << (b & 31);
}
[[noinline]] static u32x2 op259(in u32x2 a, in u32x2 b) {
    return a >> (b & 31);
}
[[noinline]] static u32x2 op260(in u32x2 a, in u32x2 b) {
    return a / b;
}
[[noinline]] static u32x2 load_div_u32x2() {
    u32x2 v;
    v[0] = div_u32x2[0];
    v[1] = div_u32x2[1];
    return v;
}
[[noinline]] static u32x2 op261(in u32x2 a, in u32x2 b) {
    return a % b;
}
[[noinline]] static i32x2 op262(in u32x2 a, in u32x2 b) {
    return a == b;
}
[[noinline]] static i32x2 op263(in u32x2 a) {
    return a == 0;
}
[[noinline]] static i32x2 op264(in u32x2 a) {
    return 0 == a;
}
[[noinline]] static i32x2 op265(in u32x2 a, in u32x2 b) {
    return a != b;
}
[[noinline]] static i32x2 op266(in u32x2 a) {
    return a != 0;
}
[[noinline]] static i32x2 op267(in u32x2 a) {
    return 0 != a;
}
[[noinline]] static i32x2 op268(in u32x2 a, in u32x2 b) {
    return a < b;
}
[[noinline]] static i32x2 op269(in u32x2 a) {
    return a < 0;
}
[[noinline]] static i32x2 op270(in u32x2 a) {
    return 0 < a;
}
[[noinline]] static i32x2 op271(in u32x2 a, in u32x2 b) {
    return a <= b;
}
[[noinline]] static i32x2 op272(in u32x2 a) {
    return a <= 0;
}
[[noinline]] static i32x2 op273(in u32x2 a) {
    return 0 <= a;
}
[[noinline]] static i32x2 op274(in u32x2 a, in u32x2 b) {
    return a > b;
}
[[noinline]] static i32x2 op275(in u32x2 a) {
    return a > 0;
}
[[noinline]] static i32x2 op276(in u32x2 a) {
    return 0 > a;
}
[[noinline]] static i32x2 op277(in u32x2 a, in u32x2 b) {
    return a >= b;
}
[[noinline]] static i32x2 op278(in u32x2 a) {
    return a >= 0;
}
[[noinline]] static i32x2 op279(in u32x2 a) {
    return 0 >= a;
}
[[noinline]] static i32x2 load_i32x2_a() {
    i32x2 v;
    v[0] = in_i32x2_a[0];
    v[1] = in_i32x2_a[1];
    return v;
}
[[noinline]] static i32x2 op280(in i32x2 a) {
    return ~a;
}
[[noinline]] static i32x2 op281(in i32x2 a) {
    return -a;
}
[[noinline]] static i32x2 op282(in i32x2 a) {
    return a << 1;
}
[[noinline]] static i32x2 op283(in i32x2 a) {
    return a >> 1;
}
[[noinline]] static i32x2 op284(in i32x2 a) {
    return a << 16;
}
[[noinline]] static i32x2 op285(in i32x2 a) {
    return a >> 16;
}
[[noinline]] static i32x2 op286(in i32x2 a) {
    return a << 31;
}
[[noinline]] static i32x2 op287(in i32x2 a) {
    return a >> 31;
}
[[noinline]] static i32x2 op288(in i32x2 a) {
    return !a;
}
[[noinline]] static i32x2 load_i32x2_b() {
    i32x2 v;
    v[0] = in_i32x2_b[0];
    v[1] = in_i32x2_b[1];
    return v;
}
[[noinline]] static i32x2 op289(in i32x2 a, in i32x2 b) {
    return a + b;
}
[[noinline]] static i32x2 op290(in i32x2 a, in i32x2 b) {
    return a - b;
}
[[noinline]] static i32x2 op291(in i32x2 a, in i32x2 b) {
    return a * b;
}
[[noinline]] static i32x2 op292(in i32x2 a, in i32x2 b) {
    return a & b;
}
[[noinline]] static i32x2 op293(in i32x2 a, in i32x2 b) {
    return a | b;
}
[[noinline]] static i32x2 op294(in i32x2 a, in i32x2 b) {
    return a ^ b;
}
[[noinline]] static i32x2 op295(in i32x2 a, in i32x2 b) {
    return a & ~b;
}
[[noinline]] static i32x2 op296(in i32x2 a, in i32x2 b) {
    return a | ~b;
}
[[noinline]] static i32x2 op297(in i32x2 a, in i32x2 b) {
    return a << (b & 31);
}
[[noinline]] static i32x2 op298(in i32x2 a, in i32x2 b) {
    return a >> (b & 31);
}
[[noinline]] static i32x2 op299(in i32x2 a, in i32x2 b) {
    return a / b;
}
[[noinline]] static i32x2 load_div_i32x2() {
    i32x2 v;
    v[0] = div_i32x2[0];
    v[1] = div_i32x2[1];
    return v;
}
[[noinline]] static i32x2 op300(in i32x2 a, in i32x2 b) {
    return a % b;
}
[[noinline]] static i32x2 op301(in i32x2 a, in i32x2 b) {
    return a == b;
}
[[noinline]] static i32x2 op302(in i32x2 a) {
    return a == 0;
}
[[noinline]] static i32x2 op303(in i32x2 a) {
    return 0 == a;
}
[[noinline]] static i32x2 op304(in i32x2 a, in i32x2 b) {
    return a != b;
}
[[noinline]] static i32x2 op305(in i32x2 a) {
    return a != 0;
}
[[noinline]] static i32x2 op306(in i32x2 a) {
    return 0 != a;
}
[[noinline]] static i32x2 op307(in i32x2 a, in i32x2 b) {
    return a < b;
}
[[noinline]] static i32x2 op308(in i32x2 a) {
    return a < 0;
}
[[noinline]] static i32x2 op309(in i32x2 a) {
    return 0 < a;
}
[[noinline]] static i32x2 op310(in i32x2 a, in i32x2 b) {
    return a <= b;
}
[[noinline]] static i32x2 op311(in i32x2 a) {
    return a <= 0;
}
[[noinline]] static i32x2 op312(in i32x2 a) {
    return 0 <= a;
}
[[noinline]] static i32x2 op313(in i32x2 a, in i32x2 b) {
    return a > b;
}
[[noinline]] static i32x2 op314(in i32x2 a) {
    return a > 0;
}
[[noinline]] static i32x2 op315(in i32x2 a) {
    return 0 > a;
}
[[noinline]] static i32x2 op316(in i32x2 a, in i32x2 b) {
    return a >= b;
}
[[noinline]] static i32x2 op317(in i32x2 a) {
    return a >= 0;
}
[[noinline]] static i32x2 op318(in i32x2 a) {
    return 0 >= a;
}
[[noinline]] static f32x4 load_f32x4_a() {
    f32x4 v;
    v[0] = in_f32x4_a[0];
    v[1] = in_f32x4_a[1];
    v[2] = in_f32x4_a[2];
    v[3] = in_f32x4_a[3];
    return v;
}
[[noinline]] static f32x4 load_f32x4_b() {
    f32x4 v;
    v[0] = in_f32x4_b[0];
    v[1] = in_f32x4_b[1];
    v[2] = in_f32x4_b[2];
    v[3] = in_f32x4_b[3];
    return v;
}
[[noinline]] static f32x4 op319(in f32x4 a, in f32x4 b) {
    return a + b;
}
[[noinline]] static f32x4 op320(in f32x4 a, in f32x4 b) {
    return a - b;
}
[[noinline]] static f32x4 op321(in f32x4 a, in f32x4 b) {
    return a * b;
}
[[noinline]] static f32x4 op322(in f32x4 a, in f32x4 b) {
    return a / b;
}
[[noinline]] static f32x4 op323(in f32x4 a) {
    return -a;
}
[[noinline]] static i32x4 op324(in f32x4 a, in f32x4 b) {
    return a == b;
}
[[noinline]] static i32x4 op325(in f32x4 a) {
    return a == 0.0f32;
}
[[noinline]] static i32x4 op326(in f32x4 a) {
    return 0.0f32 == a;
}
[[noinline]] static i32x4 op327(in f32x4 a, in f32x4 b) {
    return a != b;
}
[[noinline]] static i32x4 op328(in f32x4 a) {
    return a != 0.0f32;
}
[[noinline]] static i32x4 op329(in f32x4 a) {
    return 0.0f32 != a;
}
[[noinline]] static i32x4 op330(in f32x4 a, in f32x4 b) {
    return a < b;
}
[[noinline]] static i32x4 op331(in f32x4 a) {
    return a < 0.0f32;
}
[[noinline]] static i32x4 op332(in f32x4 a) {
    return 0.0f32 < a;
}
[[noinline]] static i32x4 op333(in f32x4 a, in f32x4 b) {
    return a <= b;
}
[[noinline]] static i32x4 op334(in f32x4 a) {
    return a <= 0.0f32;
}
[[noinline]] static i32x4 op335(in f32x4 a) {
    return 0.0f32 <= a;
}
[[noinline]] static i32x4 op336(in f32x4 a, in f32x4 b) {
    return a > b;
}
[[noinline]] static i32x4 op337(in f32x4 a) {
    return a > 0.0f32;
}
[[noinline]] static i32x4 op338(in f32x4 a) {
    return 0.0f32 > a;
}
[[noinline]] static i32x4 op339(in f32x4 a, in f32x4 b) {
    return a >= b;
}
[[noinline]] static i32x4 op340(in f32x4 a) {
    return a >= 0.0f32;
}
[[noinline]] static i32x4 op341(in f32x4 a) {
    return 0.0f32 >= a;
}
[[noinline]] static i32x4 op342(in f32x4 a) {
    return !a;
}
[[noinline]] static f64x2 load_f64x2_a() {
    f64x2 v;
    v[0] = in_f64x2_a[0];
    v[1] = in_f64x2_a[1];
    return v;
}
[[noinline]] static f64x2 load_f64x2_b() {
    f64x2 v;
    v[0] = in_f64x2_b[0];
    v[1] = in_f64x2_b[1];
    return v;
}
[[noinline]] static f64x2 op343(in f64x2 a, in f64x2 b) {
    return a + b;
}
[[noinline]] static f64x2 op344(in f64x2 a, in f64x2 b) {
    return a - b;
}
[[noinline]] static f64x2 op345(in f64x2 a, in f64x2 b) {
    return a * b;
}
[[noinline]] static f64x2 op346(in f64x2 a, in f64x2 b) {
    return a / b;
}
[[noinline]] static f64x2 op347(in f64x2 a) {
    return -a;
}
[[noinline]] static i64x2 op348(in f64x2 a, in f64x2 b) {
    return a == b;
}
[[noinline]] static i64x2 op349(in f64x2 a) {
    return a == 0.0f64;
}
[[noinline]] static i64x2 op350(in f64x2 a) {
    return 0.0f64 == a;
}
[[noinline]] static i64x2 op351(in f64x2 a, in f64x2 b) {
    return a != b;
}
[[noinline]] static i64x2 op352(in f64x2 a) {
    return a != 0.0f64;
}
[[noinline]] static i64x2 op353(in f64x2 a) {
    return 0.0f64 != a;
}
[[noinline]] static i64x2 op354(in f64x2 a, in f64x2 b) {
    return a < b;
}
[[noinline]] static i64x2 op355(in f64x2 a) {
    return a < 0.0f64;
}
[[noinline]] static i64x2 op356(in f64x2 a) {
    return 0.0f64 < a;
}
[[noinline]] static i64x2 op357(in f64x2 a, in f64x2 b) {
    return a <= b;
}
[[noinline]] static i64x2 op358(in f64x2 a) {
    return a <= 0.0f64;
}
[[noinline]] static i64x2 op359(in f64x2 a) {
    return 0.0f64 <= a;
}
[[noinline]] static i64x2 op360(in f64x2 a, in f64x2 b) {
    return a > b;
}
[[noinline]] static i64x2 op361(in f64x2 a) {
    return a > 0.0f64;
}
[[noinline]] static i64x2 op362(in f64x2 a) {
    return 0.0f64 > a;
}
[[noinline]] static i64x2 op363(in f64x2 a, in f64x2 b) {
    return a >= b;
}
[[noinline]] static i64x2 op364(in f64x2 a) {
    return a >= 0.0f64;
}
[[noinline]] static i64x2 op365(in f64x2 a) {
    return 0.0f64 >= a;
}
[[noinline]] static i64x2 op366(in f64x2 a) {
    return !a;
}
[[noinline]] static f32x2 load_f32x2_a() {
    f32x2 v;
    v[0] = in_f32x2_a[0];
    v[1] = in_f32x2_a[1];
    return v;
}
[[noinline]] static f32x2 load_f32x2_b() {
    f32x2 v;
    v[0] = in_f32x2_b[0];
    v[1] = in_f32x2_b[1];
    return v;
}
[[noinline]] static f32x2 op367(in f32x2 a, in f32x2 b) {
    return a + b;
}
[[noinline]] static f32x2 op368(in f32x2 a, in f32x2 b) {
    return a - b;
}
[[noinline]] static f32x2 op369(in f32x2 a, in f32x2 b) {
    return a * b;
}
[[noinline]] static f32x2 op370(in f32x2 a, in f32x2 b) {
    return a / b;
}
[[noinline]] static f32x2 op371(in f32x2 a) {
    return -a;
}
[[noinline]] static i32x2 op372(in f32x2 a, in f32x2 b) {
    return a == b;
}
[[noinline]] static i32x2 op373(in f32x2 a) {
    return a == 0.0f32;
}
[[noinline]] static i32x2 op374(in f32x2 a) {
    return 0.0f32 == a;
}
[[noinline]] static i32x2 op375(in f32x2 a, in f32x2 b) {
    return a != b;
}
[[noinline]] static i32x2 op376(in f32x2 a) {
    return a != 0.0f32;
}
[[noinline]] static i32x2 op377(in f32x2 a) {
    return 0.0f32 != a;
}
[[noinline]] static i32x2 op378(in f32x2 a, in f32x2 b) {
    return a < b;
}
[[noinline]] static i32x2 op379(in f32x2 a) {
    return a < 0.0f32;
}
[[noinline]] static i32x2 op380(in f32x2 a) {
    return 0.0f32 < a;
}
[[noinline]] static i32x2 op381(in f32x2 a, in f32x2 b) {
    return a <= b;
}
[[noinline]] static i32x2 op382(in f32x2 a) {
    return a <= 0.0f32;
}
[[noinline]] static i32x2 op383(in f32x2 a) {
    return 0.0f32 <= a;
}
[[noinline]] static i32x2 op384(in f32x2 a, in f32x2 b) {
    return a > b;
}
[[noinline]] static i32x2 op385(in f32x2 a) {
    return a > 0.0f32;
}
[[noinline]] static i32x2 op386(in f32x2 a) {
    return 0.0f32 > a;
}
[[noinline]] static i32x2 op387(in f32x2 a, in f32x2 b) {
    return a >= b;
}
[[noinline]] static i32x2 op388(in f32x2 a) {
    return a >= 0.0f32;
}
[[noinline]] static i32x2 op389(in f32x2 a) {
    return 0.0f32 >= a;
}
[[noinline]] static i32x2 op390(in f32x2 a) {
    return !a;
}

global i32 test_main() {
    { const u8x16 r1 = op1(load_u8x16_a());
    if (r1[0] != 255u8) return 1;
    if (r1[1] != 254u8) return 2;
    if (r1[2] != 0u8) return 3;
    if (r1[3] != 127u8) return 4;
    if (r1[4] != 128u8) return 5;
    if (r1[5] != 55u8) return 6;
    if (r1[6] != 252u8) return 7;
    if (r1[7] != 178u8) return 8;
    if (r1[8] != 1u8) return 9;
    if (r1[9] != 239u8) return 10;
    if (r1[10] != 156u8) return 11;
    if (r1[11] != 250u8) return 12;
    if (r1[12] != 5u8) return 13;
    if (r1[13] != 191u8) return 14;
    if (r1[14] != 224u8) return 15;
    if (r1[15] != 75u8) return 16;
    }
    { const u8x16 r17 = op2(load_u8x16_a());
    if (r17[0] != 0u8) return 17;
    if (r17[1] != 255u8) return 18;
    if (r17[2] != 1u8) return 19;
    if (r17[3] != 128u8) return 20;
    if (r17[4] != 129u8) return 21;
    if (r17[5] != 56u8) return 22;
    if (r17[6] != 253u8) return 23;
    if (r17[7] != 179u8) return 24;
    if (r17[8] != 2u8) return 25;
    if (r17[9] != 240u8) return 26;
    if (r17[10] != 157u8) return 27;
    if (r17[11] != 251u8) return 28;
    if (r17[12] != 6u8) return 29;
    if (r17[13] != 192u8) return 30;
    if (r17[14] != 225u8) return 31;
    if (r17[15] != 76u8) return 32;
    }
    { const u8x16 r33 = op3(load_u8x16_a());
    if (r33[0] != 0u8) return 33;
    if (r33[1] != 2u8) return 34;
    if (r33[2] != 254u8) return 35;
    if (r33[3] != 0u8) return 36;
    if (r33[4] != 254u8) return 37;
    if (r33[5] != 144u8) return 38;
    if (r33[6] != 6u8) return 39;
    if (r33[7] != 154u8) return 40;
    if (r33[8] != 252u8) return 41;
    if (r33[9] != 32u8) return 42;
    if (r33[10] != 198u8) return 43;
    if (r33[11] != 10u8) return 44;
    if (r33[12] != 244u8) return 45;
    if (r33[13] != 128u8) return 46;
    if (r33[14] != 62u8) return 47;
    if (r33[15] != 104u8) return 48;
    }
    { const u8x16 r49 = op4(load_u8x16_a());
    if (r49[0] != 0u8) return 49;
    if (r49[1] != 0u8) return 50;
    if (r49[2] != 127u8) return 51;
    if (r49[3] != 64u8) return 52;
    if (r49[4] != 63u8) return 53;
    if (r49[5] != 100u8) return 54;
    if (r49[6] != 1u8) return 55;
    if (r49[7] != 38u8) return 56;
    if (r49[8] != 127u8) return 57;
    if (r49[9] != 8u8) return 58;
    if (r49[10] != 49u8) return 59;
    if (r49[11] != 2u8) return 60;
    if (r49[12] != 125u8) return 61;
    if (r49[13] != 32u8) return 62;
    if (r49[14] != 15u8) return 63;
    if (r49[15] != 90u8) return 64;
    }
    { const u8x16 r65 = op5(load_u8x16_a());
    if (r65[0] != 0u8) return 65;
    if (r65[1] != 16u8) return 66;
    if (r65[2] != 240u8) return 67;
    if (r65[3] != 0u8) return 68;
    if (r65[4] != 240u8) return 69;
    if (r65[5] != 128u8) return 70;
    if (r65[6] != 48u8) return 71;
    if (r65[7] != 208u8) return 72;
    if (r65[8] != 224u8) return 73;
    if (r65[9] != 0u8) return 74;
    if (r65[10] != 48u8) return 75;
    if (r65[11] != 80u8) return 76;
    if (r65[12] != 160u8) return 77;
    if (r65[13] != 0u8) return 78;
    if (r65[14] != 240u8) return 79;
    if (r65[15] != 64u8) return 80;
    }
    { const u8x16 r81 = op6(load_u8x16_a());
    if (r81[0] != 0u8) return 81;
    if (r81[1] != 0u8) return 82;
    if (r81[2] != 15u8) return 83;
    if (r81[3] != 8u8) return 84;
    if (r81[4] != 7u8) return 85;
    if (r81[5] != 12u8) return 86;
    if (r81[6] != 0u8) return 87;
    if (r81[7] != 4u8) return 88;
    if (r81[8] != 15u8) return 89;
    if (r81[9] != 1u8) return 90;
    if (r81[10] != 6u8) return 91;
    if (r81[11] != 0u8) return 92;
    if (r81[12] != 15u8) return 93;
    if (r81[13] != 4u8) return 94;
    if (r81[14] != 1u8) return 95;
    if (r81[15] != 11u8) return 96;
    }
    { const u8x16 r97 = op7(load_u8x16_a());
    if (r97[0] != 0u8) return 97;
    if (r97[1] != 128u8) return 98;
    if (r97[2] != 128u8) return 99;
    if (r97[3] != 0u8) return 100;
    if (r97[4] != 128u8) return 101;
    if (r97[5] != 0u8) return 102;
    if (r97[6] != 128u8) return 103;
    if (r97[7] != 128u8) return 104;
    if (r97[8] != 0u8) return 105;
    if (r97[9] != 0u8) return 106;
    if (r97[10] != 128u8) return 107;
    if (r97[11] != 128u8) return 108;
    if (r97[12] != 0u8) return 109;
    if (r97[13] != 0u8) return 110;
    if (r97[14] != 128u8) return 111;
    if (r97[15] != 0u8) return 112;
    }
    { const u8x16 r113 = op8(load_u8x16_a());
    if (r113[0] != 0u8) return 113;
    if (r113[1] != 0u8) return 114;
    if (r113[2] != 1u8) return 115;
    if (r113[3] != 1u8) return 116;
    if (r113[4] != 0u8) return 117;
    if (r113[5] != 1u8) return 118;
    if (r113[6] != 0u8) return 119;
    if (r113[7] != 0u8) return 120;
    if (r113[8] != 1u8) return 121;
    if (r113[9] != 0u8) return 122;
    if (r113[10] != 0u8) return 123;
    if (r113[11] != 0u8) return 124;
    if (r113[12] != 1u8) return 125;
    if (r113[13] != 0u8) return 126;
    if (r113[14] != 0u8) return 127;
    if (r113[15] != 1u8) return 128;
    }
    { const i8x16 r129 = op9(load_u8x16_a());
    if (r129[0] != (i8)255u8) return 129;
    if (r129[1] != (i8)0u8) return 130;
    if (r129[2] != (i8)0u8) return 131;
    if (r129[3] != (i8)0u8) return 132;
    if (r129[4] != (i8)0u8) return 133;
    if (r129[5] != (i8)0u8) return 134;
    if (r129[6] != (i8)0u8) return 135;
    if (r129[7] != (i8)0u8) return 136;
    if (r129[8] != (i8)0u8) return 137;
    if (r129[9] != (i8)0u8) return 138;
    if (r129[10] != (i8)0u8) return 139;
    if (r129[11] != (i8)0u8) return 140;
    if (r129[12] != (i8)0u8) return 141;
    if (r129[13] != (i8)0u8) return 142;
    if (r129[14] != (i8)0u8) return 143;
    if (r129[15] != (i8)0u8) return 144;
    }
    { const i8x16 r145 = op10(load_i8x16_a());
    if (r145[0] != (i8)255u8) return 145;
    if (r145[1] != (i8)254u8) return 146;
    if (r145[2] != (i8)0u8) return 147;
    if (r145[3] != (i8)127u8) return 148;
    if (r145[4] != (i8)128u8) return 149;
    if (r145[5] != (i8)99u8) return 150;
    if (r145[6] != (i8)252u8) return 151;
    if (r145[7] != (i8)178u8) return 152;
    if (r145[8] != (i8)1u8) return 153;
    if (r145[9] != (i8)239u8) return 154;
    if (r145[10] != (i8)98u8) return 155;
    if (r145[11] != (i8)250u8) return 156;
    if (r145[12] != (i8)5u8) return 157;
    if (r145[13] != (i8)191u8) return 158;
    if (r145[14] != (i8)30u8) return 159;
    if (r145[15] != (i8)155u8) return 160;
    }
    { const i8x16 r161 = op11(load_i8x16_a());
    if (r161[0] != (i8)0u8) return 161;
    if (r161[1] != (i8)255u8) return 162;
    if (r161[2] != (i8)1u8) return 163;
    if (r161[3] != (i8)128u8) return 164;
    if (r161[4] != (i8)129u8) return 165;
    if (r161[5] != (i8)100u8) return 166;
    if (r161[6] != (i8)253u8) return 167;
    if (r161[7] != (i8)179u8) return 168;
    if (r161[8] != (i8)2u8) return 169;
    if (r161[9] != (i8)240u8) return 170;
    if (r161[10] != (i8)99u8) return 171;
    if (r161[11] != (i8)251u8) return 172;
    if (r161[12] != (i8)6u8) return 173;
    if (r161[13] != (i8)192u8) return 174;
    if (r161[14] != (i8)31u8) return 175;
    if (r161[15] != (i8)156u8) return 176;
    }
    { const i8x16 r177 = op12(load_i8x16_a());
    if (r177[0] != (i8)0u8) return 177;
    if (r177[1] != (i8)2u8) return 178;
    if (r177[2] != (i8)254u8) return 179;
    if (r177[3] != (i8)0u8) return 180;
    if (r177[4] != (i8)254u8) return 181;
    if (r177[5] != (i8)56u8) return 182;
    if (r177[6] != (i8)6u8) return 183;
    if (r177[7] != (i8)154u8) return 184;
    if (r177[8] != (i8)252u8) return 185;
    if (r177[9] != (i8)32u8) return 186;
    if (r177[10] != (i8)58u8) return 187;
    if (r177[11] != (i8)10u8) return 188;
    if (r177[12] != (i8)244u8) return 189;
    if (r177[13] != (i8)128u8) return 190;
    if (r177[14] != (i8)194u8) return 191;
    if (r177[15] != (i8)200u8) return 192;
    }
    { const i8x16 r193 = op13(load_i8x16_a());
    if (r193[0] != (i8)0u8) return 193;
    if (r193[1] != (i8)0u8) return 194;
    if (r193[2] != (i8)255u8) return 195;
    if (r193[3] != (i8)192u8) return 196;
    if (r193[4] != (i8)63u8) return 197;
    if (r193[5] != (i8)206u8) return 198;
    if (r193[6] != (i8)1u8) return 199;
    if (r193[7] != (i8)38u8) return 200;
    if (r193[8] != (i8)255u8) return 201;
    if (r193[9] != (i8)8u8) return 202;
    if (r193[10] != (i8)206u8) return 203;
    if (r193[11] != (i8)2u8) return 204;
    if (r193[12] != (i8)253u8) return 205;
    if (r193[13] != (i8)32u8) return 206;
    if (r193[14] != (i8)240u8) return 207;
    if (r193[15] != (i8)50u8) return 208;
    }
    { const i8x16 r209 = op14(load_i8x16_a());
    if (r209[0] != (i8)0u8) return 209;
    if (r209[1] != (i8)16u8) return 210;
    if (r209[2] != (i8)240u8) return 211;
    if (r209[3] != (i8)0u8) return 212;
    if (r209[4] != (i8)240u8) return 213;
    if (r209[5] != (i8)192u8) return 214;
    if (r209[6] != (i8)48u8) return 215;
    if (r209[7] != (i8)208u8) return 216;
    if (r209[8] != (i8)224u8) return 217;
    if (r209[9] != (i8)0u8) return 218;
    if (r209[10] != (i8)208u8) return 219;
    if (r209[11] != (i8)80u8) return 220;
    if (r209[12] != (i8)160u8) return 221;
    if (r209[13] != (i8)0u8) return 222;
    if (r209[14] != (i8)16u8) return 223;
    if (r209[15] != (i8)64u8) return 224;
    }
    { const i8x16 r225 = op15(load_i8x16_a());
    if (r225[0] != (i8)0u8) return 225;
    if (r225[1] != (i8)0u8) return 226;
    if (r225[2] != (i8)255u8) return 227;
    if (r225[3] != (i8)248u8) return 228;
    if (r225[4] != (i8)7u8) return 229;
    if (r225[5] != (i8)249u8) return 230;
    if (r225[6] != (i8)0u8) return 231;
    if (r225[7] != (i8)4u8) return 232;
    if (r225[8] != (i8)255u8) return 233;
    if (r225[9] != (i8)1u8) return 234;
    if (r225[10] != (i8)249u8) return 235;
    if (r225[11] != (i8)0u8) return 236;
    if (r225[12] != (i8)255u8) return 237;
    if (r225[13] != (i8)4u8) return 238;
    if (r225[14] != (i8)254u8) return 239;
    if (r225[15] != (i8)6u8) return 240;
    }
    { const i8x16 r241 = op16(load_i8x16_a());
    if (r241[0] != (i8)0u8) return 241;
    if (r241[1] != (i8)128u8) return 242;
    if (r241[2] != (i8)128u8) return 243;
    if (r241[3] != (i8)0u8) return 244;
    if (r241[4] != (i8)128u8) return 245;
    if (r241[5] != (i8)0u8) return 246;
    if (r241[6] != (i8)128u8) return 247;
    if (r241[7] != (i8)128u8) return 248;
    if (r241[8] != (i8)0u8) return 249;
    if (r241[9] != (i8)0u8) return 250;
    if (r241[10] != (i8)128u8) return 251;
    if (r241[11] != (i8)128u8) return 252;
    if (r241[12] != (i8)0u8) return 253;
    if (r241[13] != (i8)0u8) return 254;
    if (r241[14] != (i8)128u8) return 255;
    if (r241[15] != (i8)0u8) return 256;
    }
    { const i8x16 r257 = op17(load_i8x16_a());
    if (r257[0] != (i8)0u8) return 257;
    if (r257[1] != (i8)0u8) return 258;
    if (r257[2] != (i8)255u8) return 259;
    if (r257[3] != (i8)255u8) return 260;
    if (r257[4] != (i8)0u8) return 261;
    if (r257[5] != (i8)255u8) return 262;
    if (r257[6] != (i8)0u8) return 263;
    if (r257[7] != (i8)0u8) return 264;
    if (r257[8] != (i8)255u8) return 265;
    if (r257[9] != (i8)0u8) return 266;
    if (r257[10] != (i8)255u8) return 267;
    if (r257[11] != (i8)0u8) return 268;
    if (r257[12] != (i8)255u8) return 269;
    if (r257[13] != (i8)0u8) return 270;
    if (r257[14] != (i8)255u8) return 271;
    if (r257[15] != (i8)0u8) return 272;
    }
    { const i8x16 r273 = op18(load_i8x16_a());
    if (r273[0] != (i8)255u8) return 273;
    if (r273[1] != (i8)0u8) return 274;
    if (r273[2] != (i8)0u8) return 275;
    if (r273[3] != (i8)0u8) return 276;
    if (r273[4] != (i8)0u8) return 277;
    if (r273[5] != (i8)0u8) return 278;
    if (r273[6] != (i8)0u8) return 279;
    if (r273[7] != (i8)0u8) return 280;
    if (r273[8] != (i8)0u8) return 281;
    if (r273[9] != (i8)0u8) return 282;
    if (r273[10] != (i8)0u8) return 283;
    if (r273[11] != (i8)0u8) return 284;
    if (r273[12] != (i8)0u8) return 285;
    if (r273[13] != (i8)0u8) return 286;
    if (r273[14] != (i8)0u8) return 287;
    if (r273[15] != (i8)0u8) return 288;
    }
    { const u16x8 r289 = op19(load_u16x8_a());
    if (r289[0] != 65535u16) return 289;
    if (r289[1] != 65534u16) return 290;
    if (r289[2] != 0u16) return 291;
    if (r289[3] != 32767u16) return 292;
    if (r289[4] != 32768u16) return 293;
    if (r289[5] != 25535u16) return 294;
    if (r289[6] != 65532u16) return 295;
    if (r289[7] != 64301u16) return 296;
    }
    { const u16x8 r297 = op20(load_u16x8_a());
    if (r297[0] != 0u16) return 297;
    if (r297[1] != 65535u16) return 298;
    if (r297[2] != 1u16) return 299;
    if (r297[3] != 32768u16) return 300;
    if (r297[4] != 32769u16) return 301;
    if (r297[5] != 25536u16) return 302;
    if (r297[6] != 65533u16) return 303;
    if (r297[7] != 64302u16) return 304;
    }
    { const u16x8 r305 = op21(load_u16x8_a());
    if (r305[0] != 0u16) return 305;
    if (r305[1] != 2u16) return 306;
    if (r305[2] != 65534u16) return 307;
    if (r305[3] != 0u16) return 308;
    if (r305[4] != 65534u16) return 309;
    if (r305[5] != 14464u16) return 310;
    if (r305[6] != 6u16) return 311;
    if (r305[7] != 2468u16) return 312;
    }
    { const u16x8 r313 = op22(load_u16x8_a());
    if (r313[0] != 0u16) return 313;
    if (r313[1] != 0u16) return 314;
    if (r313[2] != 32767u16) return 315;
    if (r313[3] != 16384u16) return 316;
    if (r313[4] != 16383u16) return 317;
    if (r313[5] != 20000u16) return 318;
    if (r313[6] != 1u16) return 319;
    if (r313[7] != 617u16) return 320;
    }
    { const u16x8 r321 = op23(load_u16x8_a());
    if (r321[0] != 0u16) return 321;
    if (r321[1] != 256u16) return 322;
    if (r321[2] != 65280u16) return 323;
    if (r321[3] != 0u16) return 324;
    if (r321[4] != 65280u16) return 325;
    if (r321[5] != 16384u16) return 326;
    if (r321[6] != 768u16) return 327;
    if (r321[7] != 53760u16) return 328;
    }
    { const u16x8 r329 = op24(load_u16x8_a());
    if (r329[0] != 0u16) return 329;
    if (r329[1] != 0u16) return 330;
    if (r329[2] != 255u16) return 331;
    if (r329[3] != 128u16) return 332;
    if (r329[4] != 127u16) return 333;
    if (r329[5] != 156u16) return 334;
    if (r329[6] != 0u16) return 335;
    if (r329[7] != 4u16) return 336;
    }
    { const u16x8 r337 = op25(load_u16x8_a());
    if (r337[0] != 0u16) return 337;
    if (r337[1] != 32768u16) return 338;
    if (r337[2] != 32768u16) return 339;
    if (r337[3] != 0u16) return 340;
    if (r337[4] != 32768u16) return 341;
    if (r337[5] != 0u16) return 342;
    if (r337[6] != 32768u16) return 343;
    if (r337[7] != 0u16) return 344;
    }
    { const u16x8 r345 = op26(load_u16x8_a());
    if (r345[0] != 0u16) return 345;
    if (r345[1] != 0u16) return 346;
    if (r345[2] != 1u16) return 347;
    if (r345[3] != 1u16) return 348;
    if (r345[4] != 0u16) return 349;
    if (r345[5] != 1u16) return 350;
    if (r345[6] != 0u16) return 351;
    if (r345[7] != 0u16) return 352;
    }
    { const i16x8 r353 = op27(load_u16x8_a());
    if (r353[0] != (i16)65535u16) return 353;
    if (r353[1] != (i16)0u16) return 354;
    if (r353[2] != (i16)0u16) return 355;
    if (r353[3] != (i16)0u16) return 356;
    if (r353[4] != (i16)0u16) return 357;
    if (r353[5] != (i16)0u16) return 358;
    if (r353[6] != (i16)0u16) return 359;
    if (r353[7] != (i16)0u16) return 360;
    }
    { const i16x8 r361 = op28(load_i16x8_a());
    if (r361[0] != (i16)65535u16) return 361;
    if (r361[1] != (i16)65534u16) return 362;
    if (r361[2] != (i16)0u16) return 363;
    if (r361[3] != (i16)32767u16) return 364;
    if (r361[4] != (i16)32768u16) return 365;
    if (r361[5] != (i16)19999u16) return 366;
    if (r361[6] != (i16)65532u16) return 367;
    if (r361[7] != (i16)64301u16) return 368;
    }
    { const i16x8 r369 = op29(load_i16x8_a());
    if (r369[0] != (i16)0u16) return 369;
    if (r369[1] != (i16)65535u16) return 370;
    if (r369[2] != (i16)1u16) return 371;
    if (r369[3] != (i16)32768u16) return 372;
    if (r369[4] != (i16)32769u16) return 373;
    if (r369[5] != (i16)20000u16) return 374;
    if (r369[6] != (i16)65533u16) return 375;
    if (r369[7] != (i16)64302u16) return 376;
    }
    { const i16x8 r377 = op30(load_i16x8_a());
    if (r377[0] != (i16)0u16) return 377;
    if (r377[1] != (i16)2u16) return 378;
    if (r377[2] != (i16)65534u16) return 379;
    if (r377[3] != (i16)0u16) return 380;
    if (r377[4] != (i16)65534u16) return 381;
    if (r377[5] != (i16)25536u16) return 382;
    if (r377[6] != (i16)6u16) return 383;
    if (r377[7] != (i16)2468u16) return 384;
    }
    { const i16x8 r385 = op31(load_i16x8_a());
    if (r385[0] != (i16)0u16) return 385;
    if (r385[1] != (i16)0u16) return 386;
    if (r385[2] != (i16)65535u16) return 387;
    if (r385[3] != (i16)49152u16) return 388;
    if (r385[4] != (i16)16383u16) return 389;
    if (r385[5] != (i16)55536u16) return 390;
    if (r385[6] != (i16)1u16) return 391;
    if (r385[7] != (i16)617u16) return 392;
    }
    { const i16x8 r393 = op32(load_i16x8_a());
    if (r393[0] != (i16)0u16) return 393;
    if (r393[1] != (i16)256u16) return 394;
    if (r393[2] != (i16)65280u16) return 395;
    if (r393[3] != (i16)0u16) return 396;
    if (r393[4] != (i16)65280u16) return 397;
    if (r393[5] != (i16)57344u16) return 398;
    if (r393[6] != (i16)768u16) return 399;
    if (r393[7] != (i16)53760u16) return 400;
    }
    { const i16x8 r401 = op33(load_i16x8_a());
    if (r401[0] != (i16)0u16) return 401;
    if (r401[1] != (i16)0u16) return 402;
    if (r401[2] != (i16)65535u16) return 403;
    if (r401[3] != (i16)65408u16) return 404;
    if (r401[4] != (i16)127u16) return 405;
    if (r401[5] != (i16)65457u16) return 406;
    if (r401[6] != (i16)0u16) return 407;
    if (r401[7] != (i16)4u16) return 408;
    }
    { const i16x8 r409 = op34(load_i16x8_a());
    if (r409[0] != (i16)0u16) return 409;
    if (r409[1] != (i16)32768u16) return 410;
    if (r409[2] != (i16)32768u16) return 411;
    if (r409[3] != (i16)0u16) return 412;
    if (r409[4] != (i16)32768u16) return 413;
    if (r409[5] != (i16)0u16) return 414;
    if (r409[6] != (i16)32768u16) return 415;
    if (r409[7] != (i16)0u16) return 416;
    }
    { const i16x8 r417 = op35(load_i16x8_a());
    if (r417[0] != (i16)0u16) return 417;
    if (r417[1] != (i16)0u16) return 418;
    if (r417[2] != (i16)65535u16) return 419;
    if (r417[3] != (i16)65535u16) return 420;
    if (r417[4] != (i16)0u16) return 421;
    if (r417[5] != (i16)65535u16) return 422;
    if (r417[6] != (i16)0u16) return 423;
    if (r417[7] != (i16)0u16) return 424;
    }
    { const i16x8 r425 = op36(load_i16x8_a());
    if (r425[0] != (i16)65535u16) return 425;
    if (r425[1] != (i16)0u16) return 426;
    if (r425[2] != (i16)0u16) return 427;
    if (r425[3] != (i16)0u16) return 428;
    if (r425[4] != (i16)0u16) return 429;
    if (r425[5] != (i16)0u16) return 430;
    if (r425[6] != (i16)0u16) return 431;
    if (r425[7] != (i16)0u16) return 432;
    }
    { const u32x4 r433 = op37(load_u32x4_a());
    if (r433[0] != 4294967295u32) return 433;
    if (r433[1] != 4294967294u32) return 434;
    if (r433[2] != 0u32) return 435;
    if (r433[3] != 2147483647u32) return 436;
    }
    { const u32x4 r437 = op38(load_u32x4_a());
    if (r437[0] != 0u32) return 437;
    if (r437[1] != 4294967295u32) return 438;
    if (r437[2] != 1u32) return 439;
    if (r437[3] != 2147483648u32) return 440;
    }
    { const u32x4 r441 = op39(load_u32x4_a());
    if (r441[0] != 0u32) return 441;
    if (r441[1] != 2u32) return 442;
    if (r441[2] != 4294967294u32) return 443;
    if (r441[3] != 0u32) return 444;
    }
    { const u32x4 r445 = op40(load_u32x4_a());
    if (r445[0] != 0u32) return 445;
    if (r445[1] != 0u32) return 446;
    if (r445[2] != 2147483647u32) return 447;
    if (r445[3] != 1073741824u32) return 448;
    }
    { const u32x4 r449 = op41(load_u32x4_a());
    if (r449[0] != 0u32) return 449;
    if (r449[1] != 65536u32) return 450;
    if (r449[2] != 4294901760u32) return 451;
    if (r449[3] != 0u32) return 452;
    }
    { const u32x4 r453 = op42(load_u32x4_a());
    if (r453[0] != 0u32) return 453;
    if (r453[1] != 0u32) return 454;
    if (r453[2] != 65535u32) return 455;
    if (r453[3] != 32768u32) return 456;
    }
    { const u32x4 r457 = op43(load_u32x4_a());
    if (r457[0] != 0u32) return 457;
    if (r457[1] != 2147483648u32) return 458;
    if (r457[2] != 2147483648u32) return 459;
    if (r457[3] != 0u32) return 460;
    }
    { const u32x4 r461 = op44(load_u32x4_a());
    if (r461[0] != 0u32) return 461;
    if (r461[1] != 0u32) return 462;
    if (r461[2] != 1u32) return 463;
    if (r461[3] != 1u32) return 464;
    }
    { const i32x4 r465 = op45(load_u32x4_a());
    if (r465[0] != (i32)4294967295u32) return 465;
    if (r465[1] != (i32)0u32) return 466;
    if (r465[2] != (i32)0u32) return 467;
    if (r465[3] != (i32)0u32) return 468;
    }
    { const u32x4 r469 = op46(load_u32x4_a(), load_u32x4_b());
    if (r469[0] != 7u32) return 469;
    if (r469[1] != 0u32) return 470;
    if (r469[2] != 2u32) return 471;
    if (r469[3] != 2147483650u32) return 472;
    }
    { const u32x4 r473 = op47(load_u32x4_a(), load_u32x4_b());
    if (r473[0] != 4294967289u32) return 473;
    if (r473[1] != 2u32) return 474;
    if (r473[2] != 4294967292u32) return 475;
    if (r473[3] != 2147483646u32) return 476;
    }
    { const u32x4 r477 = op48(load_u32x4_a(), load_u32x4_b());
    if (r477[0] != 0u32) return 477;
    if (r477[1] != 4294967295u32) return 478;
    if (r477[2] != 4294967293u32) return 479;
    if (r477[3] != 0u32) return 480;
    }
    { const u32x4 r481 = op49(load_u32x4_a(), load_u32x4_b());
    if (r481[0] != 0u32) return 481;
    if (r481[1] != 1u32) return 482;
    if (r481[2] != 3u32) return 483;
    if (r481[3] != 0u32) return 484;
    }
    { const u32x4 r485 = op50(load_u32x4_a(), load_u32x4_b());
    if (r485[0] != 7u32) return 485;
    if (r485[1] != 4294967295u32) return 486;
    if (r485[2] != 4294967295u32) return 487;
    if (r485[3] != 2147483650u32) return 488;
    }
    { const u32x4 r489 = op51(load_u32x4_a(), load_u32x4_b());
    if (r489[0] != 7u32) return 489;
    if (r489[1] != 4294967294u32) return 490;
    if (r489[2] != 4294967292u32) return 491;
    if (r489[3] != 2147483650u32) return 492;
    }
    { const u32x4 r493 = op52(load_u32x4_a(), load_u32x4_b());
    if (r493[0] != 0u32) return 493;
    if (r493[1] != 0u32) return 494;
    if (r493[2] != 4294967292u32) return 495;
    if (r493[3] != 2147483648u32) return 496;
    }
    { const u32x4 r497 = op53(load_u32x4_a(), load_u32x4_b());
    if (r497[0] != 4294967288u32) return 497;
    if (r497[1] != 1u32) return 498;
    if (r497[2] != 4294967295u32) return 499;
    if (r497[3] != 4294967293u32) return 500;
    }
    { const u32x4 r501 = op54(load_u32x4_a(), load_u32x4_b());
    if (r501[0] != 0u32) return 501;
    if (r501[1] != 2147483648u32) return 502;
    if (r501[2] != 4294967288u32) return 503;
    if (r501[3] != 0u32) return 504;
    }
    { const u32x4 r505 = op55(load_u32x4_a(), load_u32x4_b());
    if (r505[0] != 0u32) return 505;
    if (r505[1] != 0u32) return 506;
    if (r505[2] != 536870911u32) return 507;
    if (r505[3] != 536870912u32) return 508;
    }
    { const u32x4 r509 = op56(load_u32x4_a(), load_div_u32x4());
    if (r509[0] != 0u32) return 509;
    if (r509[1] != 0u32) return 510;
    if (r509[2] != 1431655765u32) return 511;
    if (r509[3] != 1073741824u32) return 512;
    }
    { const u32x4 r513 = op57(load_u32x4_a(), load_div_u32x4());
    if (r513[0] != 0u32) return 513;
    if (r513[1] != 1u32) return 514;
    if (r513[2] != 0u32) return 515;
    if (r513[3] != 0u32) return 516;
    }
    { const i32x4 r517 = op58(load_u32x4_a(), load_u32x4_b());
    if (r517[0] != (i32)0u32) return 517;
    if (r517[1] != (i32)0u32) return 518;
    if (r517[2] != (i32)0u32) return 519;
    if (r517[3] != (i32)0u32) return 520;
    }
    { const i32x4 r521 = op59(load_u32x4_a());
    if (r521[0] != (i32)4294967295u32) return 521;
    if (r521[1] != (i32)0u32) return 522;
    if (r521[2] != (i32)0u32) return 523;
    if (r521[3] != (i32)0u32) return 524;
    }
    { const i32x4 r525 = op60(load_u32x4_a());
    if (r525[0] != (i32)4294967295u32) return 525;
    if (r525[1] != (i32)0u32) return 526;
    if (r525[2] != (i32)0u32) return 527;
    if (r525[3] != (i32)0u32) return 528;
    }
    { const i32x4 r529 = op61(load_u32x4_a(), load_u32x4_b());
    if (r529[0] != (i32)4294967295u32) return 529;
    if (r529[1] != (i32)4294967295u32) return 530;
    if (r529[2] != (i32)4294967295u32) return 531;
    if (r529[3] != (i32)4294967295u32) return 532;
    }
    { const i32x4 r533 = op62(load_u32x4_a());
    if (r533[0] != (i32)0u32) return 533;
    if (r533[1] != (i32)4294967295u32) return 534;
    if (r533[2] != (i32)4294967295u32) return 535;
    if (r533[3] != (i32)4294967295u32) return 536;
    }
    { const i32x4 r537 = op63(load_u32x4_a());
    if (r537[0] != (i32)0u32) return 537;
    if (r537[1] != (i32)4294967295u32) return 538;
    if (r537[2] != (i32)4294967295u32) return 539;
    if (r537[3] != (i32)4294967295u32) return 540;
    }
    { const i32x4 r541 = op64(load_u32x4_a(), load_u32x4_b());
    if (r541[0] != (i32)4294967295u32) return 541;
    if (r541[1] != (i32)4294967295u32) return 542;
    if (r541[2] != (i32)0u32) return 543;
    if (r541[3] != (i32)0u32) return 544;
    }
    { const i32x4 r545 = op65(load_u32x4_a());
    if (r545[0] != (i32)0u32) return 545;
    if (r545[1] != (i32)0u32) return 546;
    if (r545[2] != (i32)0u32) return 547;
    if (r545[3] != (i32)0u32) return 548;
    }
    { const i32x4 r549 = op66(load_u32x4_a());
    if (r549[0] != (i32)0u32) return 549;
    if (r549[1] != (i32)4294967295u32) return 550;
    if (r549[2] != (i32)4294967295u32) return 551;
    if (r549[3] != (i32)4294967295u32) return 552;
    }
    { const i32x4 r553 = op67(load_u32x4_a(), load_u32x4_b());
    if (r553[0] != (i32)4294967295u32) return 553;
    if (r553[1] != (i32)4294967295u32) return 554;
    if (r553[2] != (i32)0u32) return 555;
    if (r553[3] != (i32)0u32) return 556;
    }
    { const i32x4 r557 = op68(load_u32x4_a());
    if (r557[0] != (i32)4294967295u32) return 557;
    if (r557[1] != (i32)0u32) return 558;
    if (r557[2] != (i32)0u32) return 559;
    if (r557[3] != (i32)0u32) return 560;
    }
    { const i32x4 r561 = op69(load_u32x4_a());
    if (r561[0] != (i32)4294967295u32) return 561;
    if (r561[1] != (i32)4294967295u32) return 562;
    if (r561[2] != (i32)4294967295u32) return 563;
    if (r561[3] != (i32)4294967295u32) return 564;
    }
    { const i32x4 r565 = op70(load_u32x4_a(), load_u32x4_b());
    if (r565[0] != (i32)0u32) return 565;
    if (r565[1] != (i32)0u32) return 566;
    if (r565[2] != (i32)4294967295u32) return 567;
    if (r565[3] != (i32)4294967295u32) return 568;
    }
    { const i32x4 r569 = op71(load_u32x4_a());
    if (r569[0] != (i32)0u32) return 569;
    if (r569[1] != (i32)4294967295u32) return 570;
    if (r569[2] != (i32)4294967295u32) return 571;
    if (r569[3] != (i32)4294967295u32) return 572;
    }
    { const i32x4 r573 = op72(load_u32x4_a());
    if (r573[0] != (i32)0u32) return 573;
    if (r573[1] != (i32)0u32) return 574;
    if (r573[2] != (i32)0u32) return 575;
    if (r573[3] != (i32)0u32) return 576;
    }
    { const i32x4 r577 = op73(load_u32x4_a(), load_u32x4_b());
    if (r577[0] != (i32)0u32) return 577;
    if (r577[1] != (i32)0u32) return 578;
    if (r577[2] != (i32)4294967295u32) return 579;
    if (r577[3] != (i32)4294967295u32) return 580;
    }
    { const i32x4 r581 = op74(load_u32x4_a());
    if (r581[0] != (i32)4294967295u32) return 581;
    if (r581[1] != (i32)4294967295u32) return 582;
    if (r581[2] != (i32)4294967295u32) return 583;
    if (r581[3] != (i32)4294967295u32) return 584;
    }
    { const i32x4 r585 = op75(load_u32x4_a());
    if (r585[0] != (i32)4294967295u32) return 585;
    if (r585[1] != (i32)0u32) return 586;
    if (r585[2] != (i32)0u32) return 587;
    if (r585[3] != (i32)0u32) return 588;
    }
    { const i32x4 r589 = op76(load_i32x4_a());
    if (r589[0] != (i32)4294967295u32) return 589;
    if (r589[1] != (i32)0u32) return 590;
    if (r589[2] != (i32)2147483648u32) return 591;
    if (r589[3] != (i32)2147483647u32) return 592;
    }
    { const i32x4 r593 = op77(load_i32x4_a());
    if (r593[0] != (i32)0u32) return 593;
    if (r593[1] != (i32)1u32) return 594;
    if (r593[2] != (i32)2147483649u32) return 595;
    if (r593[3] != (i32)2147483648u32) return 596;
    }
    { const i32x4 r597 = op78(load_i32x4_a());
    if (r597[0] != (i32)0u32) return 597;
    if (r597[1] != (i32)4294967294u32) return 598;
    if (r597[2] != (i32)4294967294u32) return 599;
    if (r597[3] != (i32)0u32) return 600;
    }
    { const i32x4 r601 = op79(load_i32x4_a());
    if (r601[0] != (i32)0u32) return 601;
    if (r601[1] != (i32)4294967295u32) return 602;
    if (r601[2] != (i32)1073741823u32) return 603;
    if (r601[3] != (i32)3221225472u32) return 604;
    }
    { const i32x4 r605 = op80(load_i32x4_a());
    if (r605[0] != (i32)0u32) return 605;
    if (r605[1] != (i32)4294901760u32) return 606;
    if (r605[2] != (i32)4294901760u32) return 607;
    if (r605[3] != (i32)0u32) return 608;
    }
    { const i32x4 r609 = op81(load_i32x4_a());
    if (r609[0] != (i32)0u32) return 609;
    if (r609[1] != (i32)4294967295u32) return 610;
    if (r609[2] != (i32)32767u32) return 611;
    if (r609[3] != (i32)4294934528u32) return 612;
    }
    { const i32x4 r613 = op82(load_i32x4_a());
    if (r613[0] != (i32)0u32) return 613;
    if (r613[1] != (i32)2147483648u32) return 614;
    if (r613[2] != (i32)2147483648u32) return 615;
    if (r613[3] != (i32)0u32) return 616;
    }
    { const i32x4 r617 = op83(load_i32x4_a());
    if (r617[0] != (i32)0u32) return 617;
    if (r617[1] != (i32)4294967295u32) return 618;
    if (r617[2] != (i32)0u32) return 619;
    if (r617[3] != (i32)4294967295u32) return 620;
    }
    { const i32x4 r621 = op84(load_i32x4_a());
    if (r621[0] != (i32)4294967295u32) return 621;
    if (r621[1] != (i32)0u32) return 622;
    if (r621[2] != (i32)0u32) return 623;
    if (r621[3] != (i32)0u32) return 624;
    }
    { const i32x4 r625 = op85(load_i32x4_a(), load_i32x4_b());
    if (r625[0] != (i32)7u32) return 625;
    if (r625[1] != (i32)4294967286u32) return 626;
    if (r625[2] != (i32)2147483646u32) return 627;
    if (r625[3] != (i32)2147483651u32) return 628;
    }
    { const i32x4 r629 = op86(load_i32x4_a(), load_i32x4_b());
    if (r629[0] != (i32)4294967289u32) return 629;
    if (r629[1] != (i32)8u32) return 630;
    if (r629[2] != (i32)2147483648u32) return 631;
    if (r629[3] != (i32)2147483645u32) return 632;
    }
    { const i32x4 r633 = op87(load_i32x4_a(), load_i32x4_b());
    if (r633[0] != (i32)0u32) return 633;
    if (r633[1] != (i32)9u32) return 634;
    if (r633[2] != (i32)2147483649u32) return 635;
    if (r633[3] != (i32)2147483648u32) return 636;
    }
    { const i32x4 r637 = op88(load_i32x4_a(), load_i32x4_b());
    if (r637[0] != (i32)0u32) return 637;
    if (r637[1] != (i32)4294967287u32) return 638;
    if (r637[2] != (i32)2147483647u32) return 639;
    if (r637[3] != (i32)0u32) return 640;
    }
    { const i32x4 r641 = op89(load_i32x4_a(), load_i32x4_b());
    if (r641[0] != (i32)7u32) return 641;
    if (r641[1] != (i32)4294967295u32) return 642;
    if (r641[2] != (i32)4294967295u32) return 643;
    if (r641[3] != (i32)2147483651u32) return 644;
    }
    { const i32x4 r645 = op90(load_i32x4_a(), load_i32x4_b());
    if (r645[0] != (i32)7u32) return 645;
    if (r645[1] != (i32)8u32) return 646;
    if (r645[2] != (i32)2147483648u32) return 647;
    if (r645[3] != (i32)2147483651u32) return 648;
    }
    { const i32x4 r649 = op91(load_i32x4_a(), load_i32x4_b());
    if (r649[0] != (i32)0u32) return 649;
    if (r649[1] != (i32)8u32) return 650;
    if (r649[2] != (i32)0u32) return 651;
    if (r649[3] != (i32)2147483648u32) return 652;
    }
    { const i32x4 r653 = op92(load_i32x4_a(), load_i32x4_b());
    if (r653[0] != (i32)4294967288u32) return 653;
    if (r653[1] != (i32)4294967295u32) return 654;
    if (r653[2] != (i32)2147483647u32) return 655;
    if (r653[3] != (i32)4294967292u32) return 656;
    }
    { const i32x4 r657 = op93(load_i32x4_a(), load_i32x4_b());
    if (r657[0] != (i32)0u32) return 657;
    if (r657[1] != (i32)4286578688u32) return 658;
    if (r657[2] != (i32)2147483648u32) return 659;
    if (r657[3] != (i32)0u32) return 660;
    }
    { const i32x4 r661 = op94(load_i32x4_a(), load_i32x4_b());
    if (r661[0] != (i32)0u32) return 661;
    if (r661[1] != (i32)4294967295u32) return 662;
    if (r661[2] != (i32)0u32) return 663;
    if (r661[3] != (i32)4026531840u32) return 664;
    }
    { const i32x4 r665 = op95(load_i32x4_a(), load_div_i32x4());
    if (r665[0] != (i32)0u32) return 665;
    if (r665[1] != (i32)0u32) return 666;
    if (r665[2] != (i32)715827882u32) return 667;
    if (r665[3] != (i32)3579139414u32) return 668;
    }
    { const i32x4 r669 = op96(load_i32x4_a(), load_div_i32x4());
    if (r669[0] != (i32)0u32) return 669;
    if (r669[1] != (i32)4294967295u32) return 670;
    if (r669[2] != (i32)1u32) return 671;
    if (r669[3] != (i32)4294967294u32) return 672;
    }
    { const i32x4 r673 = op97(load_i32x4_a(), load_i32x4_b());
    if (r673[0] != (i32)0u32) return 673;
    if (r673[1] != (i32)0u32) return 674;
    if (r673[2] != (i32)0u32) return 675;
    if (r673[3] != (i32)0u32) return 676;
    }
    { const i32x4 r677 = op98(load_i32x4_a());
    if (r677[0] != (i32)4294967295u32) return 677;
    if (r677[1] != (i32)0u32) return 678;
    if (r677[2] != (i32)0u32) return 679;
    if (r677[3] != (i32)0u32) return 680;
    }
    { const i32x4 r681 = op99(load_i32x4_a());
    if (r681[0] != (i32)4294967295u32) return 681;
    if (r681[1] != (i32)0u32) return 682;
    if (r681[2] != (i32)0u32) return 683;
    if (r681[3] != (i32)0u32) return 684;
    }
    { const i32x4 r685 = op100(load_i32x4_a(), load_i32x4_b());
    if (r685[0] != (i32)4294967295u32) return 685;
    if (r685[1] != (i32)4294967295u32) return 686;
    if (r685[2] != (i32)4294967295u32) return 687;
    if (r685[3] != (i32)4294967295u32) return 688;
    }
    { const i32x4 r689 = op101(load_i32x4_a());
    if (r689[0] != (i32)0u32) return 689;
    if (r689[1] != (i32)4294967295u32) return 690;
    if (r689[2] != (i32)4294967295u32) return 691;
    if (r689[3] != (i32)4294967295u32) return 692;
    }
    { const i32x4 r693 = op102(load_i32x4_a());
    if (r693[0] != (i32)0u32) return 693;
    if (r693[1] != (i32)4294967295u32) return 694;
    if (r693[2] != (i32)4294967295u32) return 695;
    if (r693[3] != (i32)4294967295u32) return 696;
    }
    { const i32x4 r697 = op103(load_i32x4_a(), load_i32x4_b());
    if (r697[0] != (i32)4294967295u32) return 697;
    if (r697[1] != (i32)0u32) return 698;
    if (r697[2] != (i32)0u32) return 699;
    if (r697[3] != (i32)4294967295u32) return 700;
    }
    { const i32x4 r701 = op104(load_i32x4_a());
    if (r701[0] != (i32)0u32) return 701;
    if (r701[1] != (i32)4294967295u32) return 702;
    if (r701[2] != (i32)0u32) return 703;
    if (r701[3] != (i32)4294967295u32) return 704;
    }
    { const i32x4 r705 = op105(load_i32x4_a());
    if (r705[0] != (i32)0u32) return 705;
    if (r705[1] != (i32)0u32) return 706;
    if (r705[2] != (i32)4294967295u32) return 707;
    if (r705[3] != (i32)0u32) return 708;
    }
    { const i32x4 r709 = op106(load_i32x4_a(), load_i32x4_b());
    if (r709[0] != (i32)4294967295u32) return 709;
    if (r709[1] != (i32)0u32) return 710;
    if (r709[2] != (i32)0u32) return 711;
    if (r709[3] != (i32)4294967295u32) return 712;
    }
    { const i32x4 r713 = op107(load_i32x4_a());
    if (r713[0] != (i32)4294967295u32) return 713;
    if (r713[1] != (i32)4294967295u32) return 714;
    if (r713[2] != (i32)0u32) return 715;
    if (r713[3] != (i32)4294967295u32) return 716;
    }
    { const i32x4 r717 = op108(load_i32x4_a());
    if (r717[0] != (i32)4294967295u32) return 717;
    if (r717[1] != (i32)0u32) return 718;
    if (r717[2] != (i32)4294967295u32) return 719;
    if (r717[3] != (i32)0u32) return 720;
    }
    { const i32x4 r721 = op109(load_i32x4_a(), load_i32x4_b());
    if (r721[0] != (i32)0u32) return 721;
    if (r721[1] != (i32)4294967295u32) return 722;
    if (r721[2] != (i32)4294967295u32) return 723;
    if (r721[3] != (i32)0u32) return 724;
    }
    { const i32x4 r725 = op110(load_i32x4_a());
    if (r725[0] != (i32)0u32) return 725;
    if (r725[1] != (i32)0u32) return 726;
    if (r725[2] != (i32)4294967295u32) return 727;
    if (r725[3] != (i32)0u32) return 728;
    }
    { const i32x4 r729 = op111(load_i32x4_a());
    if (r729[0] != (i32)0u32) return 729;
    if (r729[1] != (i32)4294967295u32) return 730;
    if (r729[2] != (i32)0u32) return 731;
    if (r729[3] != (i32)4294967295u32) return 732;
    }
    { const i32x4 r733 = op112(load_i32x4_a(), load_i32x4_b());
    if (r733[0] != (i32)0u32) return 733;
    if (r733[1] != (i32)4294967295u32) return 734;
    if (r733[2] != (i32)4294967295u32) return 735;
    if (r733[3] != (i32)0u32) return 736;
    }
    { const i32x4 r737 = op113(load_i32x4_a());
    if (r737[0] != (i32)4294967295u32) return 737;
    if (r737[1] != (i32)0u32) return 738;
    if (r737[2] != (i32)4294967295u32) return 739;
    if (r737[3] != (i32)0u32) return 740;
    }
    { const i32x4 r741 = op114(load_i32x4_a());
    if (r741[0] != (i32)4294967295u32) return 741;
    if (r741[1] != (i32)4294967295u32) return 742;
    if (r741[2] != (i32)0u32) return 743;
    if (r741[3] != (i32)4294967295u32) return 744;
    }
    { const u64x2 r745 = op115(load_u64x2_a());
    if (r745[0] != 18446744073709551614u64) return 745;
    if (r745[1] != 0u64) return 746;
    }
    { const u64x2 r747 = op116(load_u64x2_a());
    if (r747[0] != 18446744073709551615u64) return 747;
    if (r747[1] != 1u64) return 748;
    }
    { const u64x2 r749 = op117(load_u64x2_a());
    if (r749[0] != 2u64) return 749;
    if (r749[1] != 18446744073709551614u64) return 750;
    }
    { const u64x2 r751 = op118(load_u64x2_a());
    if (r751[0] != 0u64) return 751;
    if (r751[1] != 9223372036854775807u64) return 752;
    }
    { const u64x2 r753 = op119(load_u64x2_a());
    if (r753[0] != 4294967296u64) return 753;
    if (r753[1] != 18446744069414584320u64) return 754;
    }
    { const u64x2 r755 = op120(load_u64x2_a());
    if (r755[0] != 0u64) return 755;
    if (r755[1] != 4294967295u64) return 756;
    }
    { const u64x2 r757 = op121(load_u64x2_a());
    if (r757[0] != 9223372036854775808u64) return 757;
    if (r757[1] != 9223372036854775808u64) return 758;
    }
    { const u64x2 r759 = op122(load_u64x2_a());
    if (r759[0] != 0u64) return 759;
    if (r759[1] != 1u64) return 760;
    }
    { const i64x2 r761 = op123(load_u64x2_a());
    if (r761[0] != (i64)0u64) return 761;
    if (r761[1] != (i64)0u64) return 762;
    }
    { const u64x2 r763 = op124(load_u64x2_a(), load_u64x2_b());
    if (r763[0] != 4u64) return 763;
    if (r763[1] != 18446744073709551614u64) return 764;
    }
    { const u64x2 r765 = op125(load_u64x2_a(), load_u64x2_b());
    if (r765[0] != 18446744073709551614u64) return 765;
    if (r765[1] != 0u64) return 766;
    }
    { const u64x2 r767 = op126(load_u64x2_a(), load_u64x2_b());
    if (r767[0] != 3u64) return 767;
    if (r767[1] != 1u64) return 768;
    }
    { const u64x2 r769 = op127(load_u64x2_a(), load_u64x2_b());
    if (r769[0] != 1u64) return 769;
    if (r769[1] != 18446744073709551615u64) return 770;
    }
    { const u64x2 r771 = op128(load_u64x2_a(), load_u64x2_b());
    if (r771[0] != 3u64) return 771;
    if (r771[1] != 18446744073709551615u64) return 772;
    }
    { const u64x2 r773 = op129(load_u64x2_a(), load_u64x2_b());
    if (r773[0] != 2u64) return 773;
    if (r773[1] != 0u64) return 774;
    }
    { const u64x2 r775 = op130(load_u64x2_a(), load_u64x2_b());
    if (r775[0] != 0u64) return 775;
    if (r775[1] != 0u64) return 776;
    }
    { const u64x2 r777 = op131(load_u64x2_a(), load_u64x2_b());
    if (r777[0] != 18446744073709551613u64) return 777;
    if (r777[1] != 18446744073709551615u64) return 778;
    }
    { const u64x2 r779 = op132(load_u64x2_a(), load_u64x2_b());
    if (r779[0] != 8u64) return 779;
    if (r779[1] != 9223372036854775808u64) return 780;
    }
    { const u64x2 r781 = op133(load_u64x2_a(), load_u64x2_b());
    if (r781[0] != 0u64) return 781;
    if (r781[1] != 1u64) return 782;
    }
    { const u64x2 r783 = op134(load_u64x2_a(), load_div_u64x2());
    if (r783[0] != 0u64) return 783;
    if (r783[1] != 1u64) return 784;
    }
    { const u64x2 r785 = op135(load_u64x2_a(), load_div_u64x2());
    if (r785[0] != 1u64) return 785;
    if (r785[1] != 0u64) return 786;
    }
    { const i64x2 r787 = op136(load_u64x2_a(), load_u64x2_b());
    if (r787[0] != (i64)0u64) return 787;
    if (r787[1] != (i64)18446744073709551615u64) return 788;
    }
    { const i64x2 r789 = op137(load_u64x2_a());
    if (r789[0] != (i64)0u64) return 789;
    if (r789[1] != (i64)0u64) return 790;
    }
    { const i64x2 r791 = op138(load_u64x2_a());
    if (r791[0] != (i64)0u64) return 791;
    if (r791[1] != (i64)0u64) return 792;
    }
    { const i64x2 r793 = op139(load_u64x2_a(), load_u64x2_b());
    if (r793[0] != (i64)18446744073709551615u64) return 793;
    if (r793[1] != (i64)0u64) return 794;
    }
    { const i64x2 r795 = op140(load_u64x2_a());
    if (r795[0] != (i64)18446744073709551615u64) return 795;
    if (r795[1] != (i64)18446744073709551615u64) return 796;
    }
    { const i64x2 r797 = op141(load_u64x2_a());
    if (r797[0] != (i64)18446744073709551615u64) return 797;
    if (r797[1] != (i64)18446744073709551615u64) return 798;
    }
    { const i64x2 r799 = op142(load_u64x2_a(), load_u64x2_b());
    if (r799[0] != (i64)18446744073709551615u64) return 799;
    if (r799[1] != (i64)0u64) return 800;
    }
    { const i64x2 r801 = op143(load_u64x2_a());
    if (r801[0] != (i64)0u64) return 801;
    if (r801[1] != (i64)0u64) return 802;
    }
    { const i64x2 r803 = op144(load_u64x2_a());
    if (r803[0] != (i64)18446744073709551615u64) return 803;
    if (r803[1] != (i64)18446744073709551615u64) return 804;
    }
    { const i64x2 r805 = op145(load_u64x2_a(), load_u64x2_b());
    if (r805[0] != (i64)18446744073709551615u64) return 805;
    if (r805[1] != (i64)18446744073709551615u64) return 806;
    }
    { const i64x2 r807 = op146(load_u64x2_a());
    if (r807[0] != (i64)0u64) return 807;
    if (r807[1] != (i64)0u64) return 808;
    }
    { const i64x2 r809 = op147(load_u64x2_a());
    if (r809[0] != (i64)18446744073709551615u64) return 809;
    if (r809[1] != (i64)18446744073709551615u64) return 810;
    }
    { const i64x2 r811 = op148(load_u64x2_a(), load_u64x2_b());
    if (r811[0] != (i64)0u64) return 811;
    if (r811[1] != (i64)0u64) return 812;
    }
    { const i64x2 r813 = op149(load_u64x2_a());
    if (r813[0] != (i64)18446744073709551615u64) return 813;
    if (r813[1] != (i64)18446744073709551615u64) return 814;
    }
    { const i64x2 r815 = op150(load_u64x2_a());
    if (r815[0] != (i64)0u64) return 815;
    if (r815[1] != (i64)0u64) return 816;
    }
    { const i64x2 r817 = op151(load_u64x2_a(), load_u64x2_b());
    if (r817[0] != (i64)0u64) return 817;
    if (r817[1] != (i64)18446744073709551615u64) return 818;
    }
    { const i64x2 r819 = op152(load_u64x2_a());
    if (r819[0] != (i64)18446744073709551615u64) return 819;
    if (r819[1] != (i64)18446744073709551615u64) return 820;
    }
    { const i64x2 r821 = op153(load_u64x2_a());
    if (r821[0] != (i64)0u64) return 821;
    if (r821[1] != (i64)0u64) return 822;
    }
    { const i64x2 r823 = op154(load_i64x2_a());
    if (r823[0] != (i64)0u64) return 823;
    if (r823[1] != (i64)9223372036854775808u64) return 824;
    }
    { const i64x2 r825 = op155(load_i64x2_a());
    if (r825[0] != (i64)1u64) return 825;
    if (r825[1] != (i64)9223372036854775809u64) return 826;
    }
    { const i64x2 r827 = op156(load_i64x2_a());
    if (r827[0] != (i64)18446744073709551614u64) return 827;
    if (r827[1] != (i64)18446744073709551614u64) return 828;
    }
    { const i64x2 r829 = op157(load_i64x2_a());
    if (r829[0] != (i64)18446744073709551615u64) return 829;
    if (r829[1] != (i64)4611686018427387903u64) return 830;
    }
    { const i64x2 r831 = op158(load_i64x2_a());
    if (r831[0] != (i64)18446744069414584320u64) return 831;
    if (r831[1] != (i64)18446744069414584320u64) return 832;
    }
    { const i64x2 r833 = op159(load_i64x2_a());
    if (r833[0] != (i64)18446744073709551615u64) return 833;
    if (r833[1] != (i64)2147483647u64) return 834;
    }
    { const i64x2 r835 = op160(load_i64x2_a());
    if (r835[0] != (i64)9223372036854775808u64) return 835;
    if (r835[1] != (i64)9223372036854775808u64) return 836;
    }
    { const i64x2 r837 = op161(load_i64x2_a());
    if (r837[0] != (i64)18446744073709551615u64) return 837;
    if (r837[1] != (i64)0u64) return 838;
    }
    { const i64x2 r839 = op162(load_i64x2_a());
    if (r839[0] != (i64)0u64) return 839;
    if (r839[1] != (i64)0u64) return 840;
    }
    { const i64x2 r841 = op163(load_i64x2_a(), load_i64x2_b());
    if (r841[0] != (i64)18446744073709551606u64) return 841;
    if (r841[1] != (i64)9223372036854775809u64) return 842;
    }
    { const i64x2 r843 = op164(load_i64x2_a(), load_i64x2_b());
    if (r843[0] != (i64)8u64) return 843;
    if (r843[1] != (i64)9223372036854775805u64) return 844;
    }
    { const i64x2 r845 = op165(load_i64x2_a(), load_i64x2_b());
    if (r845[0] != (i64)9u64) return 845;
    if (r845[1] != (i64)18446744073709551614u64) return 846;
    }
    { const i64x2 r847 = op166(load_i64x2_a(), load_i64x2_b());
    if (r847[0] != (i64)18446744073709551607u64) return 847;
    if (r847[1] != (i64)2u64) return 848;
    }
    { const i64x2 r849 = op167(load_i64x2_a(), load_i64x2_b());
    if (r849[0] != (i64)18446744073709551615u64) return 849;
    if (r849[1] != (i64)9223372036854775807u64) return 850;
    }
    { const i64x2 r851 = op168(load_i64x2_a(), load_i64x2_b());
    if (r851[0] != (i64)8u64) return 851;
    if (r851[1] != (i64)9223372036854775805u64) return 852;
    }
    { const i64x2 r853 = op169(load_i64x2_a(), load_i64x2_b());
    if (r853[0] != (i64)8u64) return 853;
    if (r853[1] != (i64)9223372036854775805u64) return 854;
    }
    { const i64x2 r855 = op170(load_i64x2_a(), load_i64x2_b());
    if (r855[0] != (i64)18446744073709551615u64) return 855;
    if (r855[1] != (i64)18446744073709551615u64) return 856;
    }
    { const i64x2 r857 = op171(load_i64x2_a(), load_i64x2_b());
    if (r857[0] != (i64)18410715276690587648u64) return 857;
    if (r857[1] != (i64)18446744073709551612u64) return 858;
    }
    { const i64x2 r859 = op172(load_i64x2_a(), load_i64x2_b());
    if (r859[0] != (i64)18446744073709551615u64) return 859;
    if (r859[1] != (i64)2305843009213693951u64) return 860;
    }
    { const i64x2 r861 = op173(load_i64x2_a(), load_div_i64x2());
    if (r861[0] != (i64)0u64) return 861;
    if (r861[1] != (i64)4611686018427387903u64) return 862;
    }
    { const i64x2 r863 = op174(load_i64x2_a(), load_div_i64x2());
    if (r863[0] != (i64)18446744073709551615u64) return 863;
    if (r863[1] != (i64)1u64) return 864;
    }
    { const i64x2 r865 = op175(load_i64x2_a(), load_i64x2_b());
    if (r865[0] != (i64)0u64) return 865;
    if (r865[1] != (i64)0u64) return 866;
    }
    { const i64x2 r867 = op176(load_i64x2_a());
    if (r867[0] != (i64)0u64) return 867;
    if (r867[1] != (i64)0u64) return 868;
    }
    { const i64x2 r869 = op177(load_i64x2_a());
    if (r869[0] != (i64)0u64) return 869;
    if (r869[1] != (i64)0u64) return 870;
    }
    { const i64x2 r871 = op178(load_i64x2_a(), load_i64x2_b());
    if (r871[0] != (i64)18446744073709551615u64) return 871;
    if (r871[1] != (i64)18446744073709551615u64) return 872;
    }
    { const i64x2 r873 = op179(load_i64x2_a());
    if (r873[0] != (i64)18446744073709551615u64) return 873;
    if (r873[1] != (i64)18446744073709551615u64) return 874;
    }
    { const i64x2 r875 = op180(load_i64x2_a());
    if (r875[0] != (i64)18446744073709551615u64) return 875;
    if (r875[1] != (i64)18446744073709551615u64) return 876;
    }
    { const i64x2 r877 = op181(load_i64x2_a(), load_i64x2_b());
    if (r877[0] != (i64)0u64) return 877;
    if (r877[1] != (i64)0u64) return 878;
    }
    { const i64x2 r879 = op182(load_i64x2_a());
    if (r879[0] != (i64)18446744073709551615u64) return 879;
    if (r879[1] != (i64)0u64) return 880;
    }
    { const i64x2 r881 = op183(load_i64x2_a());
    if (r881[0] != (i64)0u64) return 881;
    if (r881[1] != (i64)18446744073709551615u64) return 882;
    }
    { const i64x2 r883 = op184(load_i64x2_a(), load_i64x2_b());
    if (r883[0] != (i64)0u64) return 883;
    if (r883[1] != (i64)0u64) return 884;
    }
    { const i64x2 r885 = op185(load_i64x2_a());
    if (r885[0] != (i64)18446744073709551615u64) return 885;
    if (r885[1] != (i64)0u64) return 886;
    }
    { const i64x2 r887 = op186(load_i64x2_a());
    if (r887[0] != (i64)0u64) return 887;
    if (r887[1] != (i64)18446744073709551615u64) return 888;
    }
    { const i64x2 r889 = op187(load_i64x2_a(), load_i64x2_b());
    if (r889[0] != (i64)18446744073709551615u64) return 889;
    if (r889[1] != (i64)18446744073709551615u64) return 890;
    }
    { const i64x2 r891 = op188(load_i64x2_a());
    if (r891[0] != (i64)0u64) return 891;
    if (r891[1] != (i64)18446744073709551615u64) return 892;
    }
    { const i64x2 r893 = op189(load_i64x2_a());
    if (r893[0] != (i64)18446744073709551615u64) return 893;
    if (r893[1] != (i64)0u64) return 894;
    }
    { const i64x2 r895 = op190(load_i64x2_a(), load_i64x2_b());
    if (r895[0] != (i64)18446744073709551615u64) return 895;
    if (r895[1] != (i64)18446744073709551615u64) return 896;
    }
    { const i64x2 r897 = op191(load_i64x2_a());
    if (r897[0] != (i64)0u64) return 897;
    if (r897[1] != (i64)18446744073709551615u64) return 898;
    }
    { const i64x2 r899 = op192(load_i64x2_a());
    if (r899[0] != (i64)18446744073709551615u64) return 899;
    if (r899[1] != (i64)0u64) return 900;
    }
    { const u8x8 r901 = op193(load_u8x8_a());
    if (r901[0] != 255u8) return 901;
    if (r901[1] != 254u8) return 902;
    if (r901[2] != 0u8) return 903;
    if (r901[3] != 127u8) return 904;
    if (r901[4] != 128u8) return 905;
    if (r901[5] != 55u8) return 906;
    if (r901[6] != 252u8) return 907;
    if (r901[7] != 178u8) return 908;
    }
    { const u8x8 r909 = op194(load_u8x8_a());
    if (r909[0] != 0u8) return 909;
    if (r909[1] != 255u8) return 910;
    if (r909[2] != 1u8) return 911;
    if (r909[3] != 128u8) return 912;
    if (r909[4] != 129u8) return 913;
    if (r909[5] != 56u8) return 914;
    if (r909[6] != 253u8) return 915;
    if (r909[7] != 179u8) return 916;
    }
    { const u8x8 r917 = op195(load_u8x8_a());
    if (r917[0] != 0u8) return 917;
    if (r917[1] != 2u8) return 918;
    if (r917[2] != 254u8) return 919;
    if (r917[3] != 0u8) return 920;
    if (r917[4] != 254u8) return 921;
    if (r917[5] != 144u8) return 922;
    if (r917[6] != 6u8) return 923;
    if (r917[7] != 154u8) return 924;
    }
    { const u8x8 r925 = op196(load_u8x8_a());
    if (r925[0] != 0u8) return 925;
    if (r925[1] != 0u8) return 926;
    if (r925[2] != 127u8) return 927;
    if (r925[3] != 64u8) return 928;
    if (r925[4] != 63u8) return 929;
    if (r925[5] != 100u8) return 930;
    if (r925[6] != 1u8) return 931;
    if (r925[7] != 38u8) return 932;
    }
    { const u8x8 r933 = op197(load_u8x8_a());
    if (r933[0] != 0u8) return 933;
    if (r933[1] != 16u8) return 934;
    if (r933[2] != 240u8) return 935;
    if (r933[3] != 0u8) return 936;
    if (r933[4] != 240u8) return 937;
    if (r933[5] != 128u8) return 938;
    if (r933[6] != 48u8) return 939;
    if (r933[7] != 208u8) return 940;
    }
    { const u8x8 r941 = op198(load_u8x8_a());
    if (r941[0] != 0u8) return 941;
    if (r941[1] != 0u8) return 942;
    if (r941[2] != 15u8) return 943;
    if (r941[3] != 8u8) return 944;
    if (r941[4] != 7u8) return 945;
    if (r941[5] != 12u8) return 946;
    if (r941[6] != 0u8) return 947;
    if (r941[7] != 4u8) return 948;
    }
    { const u8x8 r949 = op199(load_u8x8_a());
    if (r949[0] != 0u8) return 949;
    if (r949[1] != 128u8) return 950;
    if (r949[2] != 128u8) return 951;
    if (r949[3] != 0u8) return 952;
    if (r949[4] != 128u8) return 953;
    if (r949[5] != 0u8) return 954;
    if (r949[6] != 128u8) return 955;
    if (r949[7] != 128u8) return 956;
    }
    { const u8x8 r957 = op200(load_u8x8_a());
    if (r957[0] != 0u8) return 957;
    if (r957[1] != 0u8) return 958;
    if (r957[2] != 1u8) return 959;
    if (r957[3] != 1u8) return 960;
    if (r957[4] != 0u8) return 961;
    if (r957[5] != 1u8) return 962;
    if (r957[6] != 0u8) return 963;
    if (r957[7] != 0u8) return 964;
    }
    { const i8x8 r965 = op201(load_u8x8_a());
    if (r965[0] != (i8)255u8) return 965;
    if (r965[1] != (i8)0u8) return 966;
    if (r965[2] != (i8)0u8) return 967;
    if (r965[3] != (i8)0u8) return 968;
    if (r965[4] != (i8)0u8) return 969;
    if (r965[5] != (i8)0u8) return 970;
    if (r965[6] != (i8)0u8) return 971;
    if (r965[7] != (i8)0u8) return 972;
    }
    { const i16x4 r973 = op202(load_i16x4_a());
    if (r973[0] != (i16)65535u16) return 973;
    if (r973[1] != (i16)65534u16) return 974;
    if (r973[2] != (i16)0u16) return 975;
    if (r973[3] != (i16)32767u16) return 976;
    }
    { const i16x4 r977 = op203(load_i16x4_a());
    if (r977[0] != (i16)0u16) return 977;
    if (r977[1] != (i16)65535u16) return 978;
    if (r977[2] != (i16)1u16) return 979;
    if (r977[3] != (i16)32768u16) return 980;
    }
    { const i16x4 r981 = op204(load_i16x4_a());
    if (r981[0] != (i16)0u16) return 981;
    if (r981[1] != (i16)2u16) return 982;
    if (r981[2] != (i16)65534u16) return 983;
    if (r981[3] != (i16)0u16) return 984;
    }
    { const i16x4 r985 = op205(load_i16x4_a());
    if (r985[0] != (i16)0u16) return 985;
    if (r985[1] != (i16)0u16) return 986;
    if (r985[2] != (i16)65535u16) return 987;
    if (r985[3] != (i16)49152u16) return 988;
    }
    { const i16x4 r989 = op206(load_i16x4_a());
    if (r989[0] != (i16)0u16) return 989;
    if (r989[1] != (i16)256u16) return 990;
    if (r989[2] != (i16)65280u16) return 991;
    if (r989[3] != (i16)0u16) return 992;
    }
    { const i16x4 r993 = op207(load_i16x4_a());
    if (r993[0] != (i16)0u16) return 993;
    if (r993[1] != (i16)0u16) return 994;
    if (r993[2] != (i16)65535u16) return 995;
    if (r993[3] != (i16)65408u16) return 996;
    }
    { const i16x4 r997 = op208(load_i16x4_a());
    if (r997[0] != (i16)0u16) return 997;
    if (r997[1] != (i16)32768u16) return 998;
    if (r997[2] != (i16)32768u16) return 999;
    if (r997[3] != (i16)0u16) return 1000;
    }
    { const i16x4 r1001 = op209(load_i16x4_a());
    if (r1001[0] != (i16)0u16) return 1001;
    if (r1001[1] != (i16)0u16) return 1002;
    if (r1001[2] != (i16)65535u16) return 1003;
    if (r1001[3] != (i16)65535u16) return 1004;
    }
    { const i16x4 r1005 = op210(load_i16x4_a());
    if (r1005[0] != (i16)65535u16) return 1005;
    if (r1005[1] != (i16)0u16) return 1006;
    if (r1005[2] != (i16)0u16) return 1007;
    if (r1005[3] != (i16)0u16) return 1008;
    }
    { const i16x4 r1009 = op211(load_i16x4_a(), load_i16x4_b());
    if (r1009[0] != (i16)7u16) return 1009;
    if (r1009[1] != (i16)65528u16) return 1010;
    if (r1009[2] != (i16)0u16) return 1011;
    if (r1009[3] != (i16)32767u16) return 1012;
    }
    { const i16x4 r1013 = op212(load_i16x4_a(), load_i16x4_b());
    if (r1013[0] != (i16)65529u16) return 1013;
    if (r1013[1] != (i16)10u16) return 1014;
    if (r1013[2] != (i16)65534u16) return 1015;
    if (r1013[3] != (i16)32769u16) return 1016;
    }
    { const i16x4 r1017 = op213(load_i16x4_a(), load_i16x4_b());
    if (r1017[0] != (i16)0u16) return 1017;
    if (r1017[1] != (i16)65527u16) return 1018;
    if (r1017[2] != (i16)65535u16) return 1019;
    if (r1017[3] != (i16)32768u16) return 1020;
    }
    { const i16x4 r1021 = op214(load_i16x4_a(), load_i16x4_b());
    if (r1021[0] != (i16)0u16) return 1021;
    if (r1021[1] != (i16)1u16) return 1022;
    if (r1021[2] != (i16)1u16) return 1023;
    if (r1021[3] != (i16)32768u16) return 1024;
    }
    { const i16x4 r1025 = op215(load_i16x4_a(), load_i16x4_b());
    if (r1025[0] != (i16)7u16) return 1025;
    if (r1025[1] != (i16)65527u16) return 1026;
    if (r1025[2] != (i16)65535u16) return 1027;
    if (r1025[3] != (i16)65535u16) return 1028;
    }
    { const i16x4 r1029 = op216(load_i16x4_a(), load_i16x4_b());
    if (r1029[0] != (i16)7u16) return 1029;
    if (r1029[1] != (i16)65526u16) return 1030;
    if (r1029[2] != (i16)65534u16) return 1031;
    if (r1029[3] != (i16)32767u16) return 1032;
    }
    { const i16x4 r1033 = op217(load_i16x4_a(), load_i16x4_b());
    if (r1033[0] != (i16)0u16) return 1033;
    if (r1033[1] != (i16)0u16) return 1034;
    if (r1033[2] != (i16)65534u16) return 1035;
    if (r1033[3] != (i16)0u16) return 1036;
    }
    { const i16x4 r1037 = op218(load_i16x4_a(), load_i16x4_b());
    if (r1037[0] != (i16)65528u16) return 1037;
    if (r1037[1] != (i16)9u16) return 1038;
    if (r1037[2] != (i16)65535u16) return 1039;
    if (r1037[3] != (i16)32768u16) return 1040;
    }
    { const i16x4 r1041 = op219(load_i16x4_a(), load_i16x4_b());
    if (r1041[0] != (i16)0u16) return 1041;
    if (r1041[1] != (i16)128u16) return 1042;
    if (r1041[2] != (i16)65534u16) return 1043;
    if (r1041[3] != (i16)0u16) return 1044;
    }
    { const i16x4 r1045 = op220(load_i16x4_a(), load_i16x4_b());
    if (r1045[0] != (i16)0u16) return 1045;
    if (r1045[1] != (i16)0u16) return 1046;
    if (r1045[2] != (i16)65535u16) return 1047;
    if (r1045[3] != (i16)65535u16) return 1048;
    }
    { const i16x4 r1049 = op221(load_i16x4_a(), load_div_i16x4());
    if (r1049[0] != (i16)0u16) return 1049;
    if (r1049[1] != (i16)0u16) return 1050;
    if (r1049[2] != (i16)65535u16) return 1051;
    if (r1049[3] != (i16)54614u16) return 1052;
    }
    { const i16x4 r1053 = op222(load_i16x4_a(), load_div_i16x4());
    if (r1053[0] != (i16)0u16) return 1053;
    if (r1053[1] != (i16)1u16) return 1054;
    if (r1053[2] != (i16)0u16) return 1055;
    if (r1053[3] != (i16)65534u16) return 1056;
    }
    { const i16x4 r1057 = op223(load_i16x4_a(), load_i16x4_b());
    if (r1057[0] != (i16)0u16) return 1057;
    if (r1057[1] != (i16)0u16) return 1058;
    if (r1057[2] != (i16)0u16) return 1059;
    if (r1057[3] != (i16)0u16) return 1060;
    }
    { const i16x4 r1061 = op224(load_i16x4_a());
    if (r1061[0] != (i16)65535u16) return 1061;
    if (r1061[1] != (i16)0u16) return 1062;
    if (r1061[2] != (i16)0u16) return 1063;
    if (r1061[3] != (i16)0u16) return 1064;
    }
    { const i16x4 r1065 = op225(load_i16x4_a());
    if (r1065[0] != (i16)65535u16) return 1065;
    if (r1065[1] != (i16)0u16) return 1066;
    if (r1065[2] != (i16)0u16) return 1067;
    if (r1065[3] != (i16)0u16) return 1068;
    }
    { const i16x4 r1069 = op226(load_i16x4_a(), load_i16x4_b());
    if (r1069[0] != (i16)65535u16) return 1069;
    if (r1069[1] != (i16)65535u16) return 1070;
    if (r1069[2] != (i16)65535u16) return 1071;
    if (r1069[3] != (i16)65535u16) return 1072;
    }
    { const i16x4 r1073 = op227(load_i16x4_a());
    if (r1073[0] != (i16)0u16) return 1073;
    if (r1073[1] != (i16)65535u16) return 1074;
    if (r1073[2] != (i16)65535u16) return 1075;
    if (r1073[3] != (i16)65535u16) return 1076;
    }
    { const i16x4 r1077 = op228(load_i16x4_a());
    if (r1077[0] != (i16)0u16) return 1077;
    if (r1077[1] != (i16)65535u16) return 1078;
    if (r1077[2] != (i16)65535u16) return 1079;
    if (r1077[3] != (i16)65535u16) return 1080;
    }
    { const i16x4 r1081 = op229(load_i16x4_a(), load_i16x4_b());
    if (r1081[0] != (i16)65535u16) return 1081;
    if (r1081[1] != (i16)0u16) return 1082;
    if (r1081[2] != (i16)65535u16) return 1083;
    if (r1081[3] != (i16)65535u16) return 1084;
    }
    { const i16x4 r1085 = op230(load_i16x4_a());
    if (r1085[0] != (i16)0u16) return 1085;
    if (r1085[1] != (i16)0u16) return 1086;
    if (r1085[2] != (i16)65535u16) return 1087;
    if (r1085[3] != (i16)65535u16) return 1088;
    }
    { const i16x4 r1089 = op231(load_i16x4_a());
    if (r1089[0] != (i16)0u16) return 1089;
    if (r1089[1] != (i16)65535u16) return 1090;
    if (r1089[2] != (i16)0u16) return 1091;
    if (r1089[3] != (i16)0u16) return 1092;
    }
    { const i16x4 r1093 = op232(load_i16x4_a(), load_i16x4_b());
    if (r1093[0] != (i16)65535u16) return 1093;
    if (r1093[1] != (i16)0u16) return 1094;
    if (r1093[2] != (i16)65535u16) return 1095;
    if (r1093[3] != (i16)65535u16) return 1096;
    }
    { const i16x4 r1097 = op233(load_i16x4_a());
    if (r1097[0] != (i16)65535u16) return 1097;
    if (r1097[1] != (i16)0u16) return 1098;
    if (r1097[2] != (i16)65535u16) return 1099;
    if (r1097[3] != (i16)65535u16) return 1100;
    }
    { const i16x4 r1101 = op234(load_i16x4_a());
    if (r1101[0] != (i16)65535u16) return 1101;
    if (r1101[1] != (i16)65535u16) return 1102;
    if (r1101[2] != (i16)0u16) return 1103;
    if (r1101[3] != (i16)0u16) return 1104;
    }
    { const i16x4 r1105 = op235(load_i16x4_a(), load_i16x4_b());
    if (r1105[0] != (i16)0u16) return 1105;
    if (r1105[1] != (i16)65535u16) return 1106;
    if (r1105[2] != (i16)0u16) return 1107;
    if (r1105[3] != (i16)0u16) return 1108;
    }
    { const i16x4 r1109 = op236(load_i16x4_a());
    if (r1109[0] != (i16)0u16) return 1109;
    if (r1109[1] != (i16)65535u16) return 1110;
    if (r1109[2] != (i16)0u16) return 1111;
    if (r1109[3] != (i16)0u16) return 1112;
    }
    { const i16x4 r1113 = op237(load_i16x4_a());
    if (r1113[0] != (i16)0u16) return 1113;
    if (r1113[1] != (i16)0u16) return 1114;
    if (r1113[2] != (i16)65535u16) return 1115;
    if (r1113[3] != (i16)65535u16) return 1116;
    }
    { const i16x4 r1117 = op238(load_i16x4_a(), load_i16x4_b());
    if (r1117[0] != (i16)0u16) return 1117;
    if (r1117[1] != (i16)65535u16) return 1118;
    if (r1117[2] != (i16)0u16) return 1119;
    if (r1117[3] != (i16)0u16) return 1120;
    }
    { const i16x4 r1121 = op239(load_i16x4_a());
    if (r1121[0] != (i16)65535u16) return 1121;
    if (r1121[1] != (i16)65535u16) return 1122;
    if (r1121[2] != (i16)0u16) return 1123;
    if (r1121[3] != (i16)0u16) return 1124;
    }
    { const i16x4 r1125 = op240(load_i16x4_a());
    if (r1125[0] != (i16)65535u16) return 1125;
    if (r1125[1] != (i16)0u16) return 1126;
    if (r1125[2] != (i16)65535u16) return 1127;
    if (r1125[3] != (i16)65535u16) return 1128;
    }
    { const u32x2 r1129 = op241(load_u32x2_a());
    if (r1129[0] != 4294967295u32) return 1129;
    if (r1129[1] != 4294967294u32) return 1130;
    }
    { const u32x2 r1131 = op242(load_u32x2_a());
    if (r1131[0] != 0u32) return 1131;
    if (r1131[1] != 4294967295u32) return 1132;
    }
    { const u32x2 r1133 = op243(load_u32x2_a());
    if (r1133[0] != 0u32) return 1133;
    if (r1133[1] != 2u32) return 1134;
    }
    { const u32x2 r1135 = op244(load_u32x2_a());
    if (r1135[0] != 0u32) return 1135;
    if (r1135[1] != 0u32) return 1136;
    }
    { const u32x2 r1137 = op245(load_u32x2_a());
    if (r1137[0] != 0u32) return 1137;
    if (r1137[1] != 65536u32) return 1138;
    }
    { const u32x2 r1139 = op246(load_u32x2_a());
    if (r1139[0] != 0u32) return 1139;
    if (r1139[1] != 0u32) return 1140;
    }
    { const u32x2 r1141 = op247(load_u32x2_a());
    if (r1141[0] != 0u32) return 1141;
    if (r1141[1] != 2147483648u32) return 1142;
    }
    { const u32x2 r1143 = op248(load_u32x2_a());
    if (r1143[0] != 0u32) return 1143;
    if (r1143[1] != 0u32) return 1144;
    }
    { const i32x2 r1145 = op249(load_u32x2_a());
    if (r1145[0] != (i32)4294967295u32) return 1145;
    if (r1145[1] != (i32)0u32) return 1146;
    }
    { const u32x2 r1147 = op250(load_u32x2_a(), load_u32x2_b());
    if (r1147[0] != 7u32) return 1147;
    if (r1147[1] != 0u32) return 1148;
    }
    { const u32x2 r1149 = op251(load_u32x2_a(), load_u32x2_b());
    if (r1149[0] != 4294967289u32) return 1149;
    if (r1149[1] != 2u32) return 1150;
    }
    { const u32x2 r1151 = op252(load_u32x2_a(), load_u32x2_b());
    if (r1151[0] != 0u32) return 1151;
    if (r1151[1] != 4294967295u32) return 1152;
    }
    { const u32x2 r1153 = op253(load_u32x2_a(), load_u32x2_b());
    if (r1153[0] != 0u32) return 1153;
    if (r1153[1] != 1u32) return 1154;
    }
    { const u32x2 r1155 = op254(load_u32x2_a(), load_u32x2_b());
    if (r1155[0] != 7u32) return 1155;
    if (r1155[1] != 4294967295u32) return 1156;
    }
    { const u32x2 r1157 = op255(load_u32x2_a(), load_u32x2_b());
    if (r1157[0] != 7u32) return 1157;
    if (r1157[1] != 4294967294u32) return 1158;
    }
    { const u32x2 r1159 = op256(load_u32x2_a(), load_u32x2_b());
    if (r1159[0] != 0u32) return 1159;
    if (r1159[1] != 0u32) return 1160;
    }
    { const u32x2 r1161 = op257(load_u32x2_a(), load_u32x2_b());
    if (r1161[0] != 4294967288u32) return 1161;
    if (r1161[1] != 1u32) return 1162;
    }
    { const u32x2 r1163 = op258(load_u32x2_a(), load_u32x2_b());
    if (r1163[0] != 0u32) return 1163;
    if (r1163[1] != 2147483648u32) return 1164;
    }
    { const u32x2 r1165 = op259(load_u32x2_a(), load_u32x2_b());
    if (r1165[0] != 0u32) return 1165;
    if (r1165[1] != 0u32) return 1166;
    }
    { const u32x2 r1167 = op260(load_u32x2_a(), load_div_u32x2());
    if (r1167[0] != 0u32) return 1167;
    if (r1167[1] != 0u32) return 1168;
    }
    { const u32x2 r1169 = op261(load_u32x2_a(), load_div_u32x2());
    if (r1169[0] != 0u32) return 1169;
    if (r1169[1] != 1u32) return 1170;
    }
    { const i32x2 r1171 = op262(load_u32x2_a(), load_u32x2_b());
    if (r1171[0] != (i32)0u32) return 1171;
    if (r1171[1] != (i32)0u32) return 1172;
    }
    { const i32x2 r1173 = op263(load_u32x2_a());
    if (r1173[0] != (i32)4294967295u32) return 1173;
    if (r1173[1] != (i32)0u32) return 1174;
    }
    { const i32x2 r1175 = op264(load_u32x2_a());
    if (r1175[0] != (i32)4294967295u32) return 1175;
    if (r1175[1] != (i32)0u32) return 1176;
    }
    { const i32x2 r1177 = op265(load_u32x2_a(), load_u32x2_b());
    if (r1177[0] != (i32)4294967295u32) return 1177;
    if (r1177[1] != (i32)4294967295u32) return 1178;
    }
    { const i32x2 r1179 = op266(load_u32x2_a());
    if (r1179[0] != (i32)0u32) return 1179;
    if (r1179[1] != (i32)4294967295u32) return 1180;
    }
    { const i32x2 r1181 = op267(load_u32x2_a());
    if (r1181[0] != (i32)0u32) return 1181;
    if (r1181[1] != (i32)4294967295u32) return 1182;
    }
    { const i32x2 r1183 = op268(load_u32x2_a(), load_u32x2_b());
    if (r1183[0] != (i32)4294967295u32) return 1183;
    if (r1183[1] != (i32)4294967295u32) return 1184;
    }
    { const i32x2 r1185 = op269(load_u32x2_a());
    if (r1185[0] != (i32)0u32) return 1185;
    if (r1185[1] != (i32)0u32) return 1186;
    }
    { const i32x2 r1187 = op270(load_u32x2_a());
    if (r1187[0] != (i32)0u32) return 1187;
    if (r1187[1] != (i32)4294967295u32) return 1188;
    }
    { const i32x2 r1189 = op271(load_u32x2_a(), load_u32x2_b());
    if (r1189[0] != (i32)4294967295u32) return 1189;
    if (r1189[1] != (i32)4294967295u32) return 1190;
    }
    { const i32x2 r1191 = op272(load_u32x2_a());
    if (r1191[0] != (i32)4294967295u32) return 1191;
    if (r1191[1] != (i32)0u32) return 1192;
    }
    { const i32x2 r1193 = op273(load_u32x2_a());
    if (r1193[0] != (i32)4294967295u32) return 1193;
    if (r1193[1] != (i32)4294967295u32) return 1194;
    }
    { const i32x2 r1195 = op274(load_u32x2_a(), load_u32x2_b());
    if (r1195[0] != (i32)0u32) return 1195;
    if (r1195[1] != (i32)0u32) return 1196;
    }
    { const i32x2 r1197 = op275(load_u32x2_a());
    if (r1197[0] != (i32)0u32) return 1197;
    if (r1197[1] != (i32)4294967295u32) return 1198;
    }
    { const i32x2 r1199 = op276(load_u32x2_a());
    if (r1199[0] != (i32)0u32) return 1199;
    if (r1199[1] != (i32)0u32) return 1200;
    }
    { const i32x2 r1201 = op277(load_u32x2_a(), load_u32x2_b());
    if (r1201[0] != (i32)0u32) return 1201;
    if (r1201[1] != (i32)0u32) return 1202;
    }
    { const i32x2 r1203 = op278(load_u32x2_a());
    if (r1203[0] != (i32)4294967295u32) return 1203;
    if (r1203[1] != (i32)4294967295u32) return 1204;
    }
    { const i32x2 r1205 = op279(load_u32x2_a());
    if (r1205[0] != (i32)4294967295u32) return 1205;
    if (r1205[1] != (i32)0u32) return 1206;
    }
    { const i32x2 r1207 = op280(load_i32x2_a());
    if (r1207[0] != (i32)4294967295u32) return 1207;
    if (r1207[1] != (i32)0u32) return 1208;
    }
    { const i32x2 r1209 = op281(load_i32x2_a());
    if (r1209[0] != (i32)0u32) return 1209;
    if (r1209[1] != (i32)1u32) return 1210;
    }
    { const i32x2 r1211 = op282(load_i32x2_a());
    if (r1211[0] != (i32)0u32) return 1211;
    if (r1211[1] != (i32)4294967294u32) return 1212;
    }
    { const i32x2 r1213 = op283(load_i32x2_a());
    if (r1213[0] != (i32)0u32) return 1213;
    if (r1213[1] != (i32)4294967295u32) return 1214;
    }
    { const i32x2 r1215 = op284(load_i32x2_a());
    if (r1215[0] != (i32)0u32) return 1215;
    if (r1215[1] != (i32)4294901760u32) return 1216;
    }
    { const i32x2 r1217 = op285(load_i32x2_a());
    if (r1217[0] != (i32)0u32) return 1217;
    if (r1217[1] != (i32)4294967295u32) return 1218;
    }
    { const i32x2 r1219 = op286(load_i32x2_a());
    if (r1219[0] != (i32)0u32) return 1219;
    if (r1219[1] != (i32)2147483648u32) return 1220;
    }
    { const i32x2 r1221 = op287(load_i32x2_a());
    if (r1221[0] != (i32)0u32) return 1221;
    if (r1221[1] != (i32)4294967295u32) return 1222;
    }
    { const i32x2 r1223 = op288(load_i32x2_a());
    if (r1223[0] != (i32)4294967295u32) return 1223;
    if (r1223[1] != (i32)0u32) return 1224;
    }
    { const i32x2 r1225 = op289(load_i32x2_a(), load_i32x2_b());
    if (r1225[0] != (i32)7u32) return 1225;
    if (r1225[1] != (i32)4294967286u32) return 1226;
    }
    { const i32x2 r1227 = op290(load_i32x2_a(), load_i32x2_b());
    if (r1227[0] != (i32)4294967289u32) return 1227;
    if (r1227[1] != (i32)8u32) return 1228;
    }
    { const i32x2 r1229 = op291(load_i32x2_a(), load_i32x2_b());
    if (r1229[0] != (i32)0u32) return 1229;
    if (r1229[1] != (i32)9u32) return 1230;
    }
    { const i32x2 r1231 = op292(load_i32x2_a(), load_i32x2_b());
    if (r1231[0] != (i32)0u32) return 1231;
    if (r1231[1] != (i32)4294967287u32) return 1232;
    }
    { const i32x2 r1233 = op293(load_i32x2_a(), load_i32x2_b());
    if (r1233[0] != (i32)7u32) return 1233;
    if (r1233[1] != (i32)4294967295u32) return 1234;
    }
    { const i32x2 r1235 = op294(load_i32x2_a(), load_i32x2_b());
    if (r1235[0] != (i32)7u32) return 1235;
    if (r1235[1] != (i32)8u32) return 1236;
    }
    { const i32x2 r1237 = op295(load_i32x2_a(), load_i32x2_b());
    if (r1237[0] != (i32)0u32) return 1237;
    if (r1237[1] != (i32)8u32) return 1238;
    }
    { const i32x2 r1239 = op296(load_i32x2_a(), load_i32x2_b());
    if (r1239[0] != (i32)4294967288u32) return 1239;
    if (r1239[1] != (i32)4294967295u32) return 1240;
    }
    { const i32x2 r1241 = op297(load_i32x2_a(), load_i32x2_b());
    if (r1241[0] != (i32)0u32) return 1241;
    if (r1241[1] != (i32)4286578688u32) return 1242;
    }
    { const i32x2 r1243 = op298(load_i32x2_a(), load_i32x2_b());
    if (r1243[0] != (i32)0u32) return 1243;
    if (r1243[1] != (i32)4294967295u32) return 1244;
    }
    { const i32x2 r1245 = op299(load_i32x2_a(), load_div_i32x2());
    if (r1245[0] != (i32)0u32) return 1245;
    if (r1245[1] != (i32)0u32) return 1246;
    }
    { const i32x2 r1247 = op300(load_i32x2_a(), load_div_i32x2());
    if (r1247[0] != (i32)0u32) return 1247;
    if (r1247[1] != (i32)4294967295u32) return 1248;
    }
    { const i32x2 r1249 = op301(load_i32x2_a(), load_i32x2_b());
    if (r1249[0] != (i32)0u32) return 1249;
    if (r1249[1] != (i32)0u32) return 1250;
    }
    { const i32x2 r1251 = op302(load_i32x2_a());
    if (r1251[0] != (i32)4294967295u32) return 1251;
    if (r1251[1] != (i32)0u32) return 1252;
    }
    { const i32x2 r1253 = op303(load_i32x2_a());
    if (r1253[0] != (i32)4294967295u32) return 1253;
    if (r1253[1] != (i32)0u32) return 1254;
    }
    { const i32x2 r1255 = op304(load_i32x2_a(), load_i32x2_b());
    if (r1255[0] != (i32)4294967295u32) return 1255;
    if (r1255[1] != (i32)4294967295u32) return 1256;
    }
    { const i32x2 r1257 = op305(load_i32x2_a());
    if (r1257[0] != (i32)0u32) return 1257;
    if (r1257[1] != (i32)4294967295u32) return 1258;
    }
    { const i32x2 r1259 = op306(load_i32x2_a());
    if (r1259[0] != (i32)0u32) return 1259;
    if (r1259[1] != (i32)4294967295u32) return 1260;
    }
    { const i32x2 r1261 = op307(load_i32x2_a(), load_i32x2_b());
    if (r1261[0] != (i32)4294967295u32) return 1261;
    if (r1261[1] != (i32)0u32) return 1262;
    }
    { const i32x2 r1263 = op308(load_i32x2_a());
    if (r1263[0] != (i32)0u32) return 1263;
    if (r1263[1] != (i32)4294967295u32) return 1264;
    }
    { const i32x2 r1265 = op309(load_i32x2_a());
    if (r1265[0] != (i32)0u32) return 1265;
    if (r1265[1] != (i32)0u32) return 1266;
    }
    { const i32x2 r1267 = op310(load_i32x2_a(), load_i32x2_b());
    if (r1267[0] != (i32)4294967295u32) return 1267;
    if (r1267[1] != (i32)0u32) return 1268;
    }
    { const i32x2 r1269 = op311(load_i32x2_a());
    if (r1269[0] != (i32)4294967295u32) return 1269;
    if (r1269[1] != (i32)4294967295u32) return 1270;
    }
    { const i32x2 r1271 = op312(load_i32x2_a());
    if (r1271[0] != (i32)4294967295u32) return 1271;
    if (r1271[1] != (i32)0u32) return 1272;
    }
    { const i32x2 r1273 = op313(load_i32x2_a(), load_i32x2_b());
    if (r1273[0] != (i32)0u32) return 1273;
    if (r1273[1] != (i32)4294967295u32) return 1274;
    }
    { const i32x2 r1275 = op314(load_i32x2_a());
    if (r1275[0] != (i32)0u32) return 1275;
    if (r1275[1] != (i32)0u32) return 1276;
    }
    { const i32x2 r1277 = op315(load_i32x2_a());
    if (r1277[0] != (i32)0u32) return 1277;
    if (r1277[1] != (i32)4294967295u32) return 1278;
    }
    { const i32x2 r1279 = op316(load_i32x2_a(), load_i32x2_b());
    if (r1279[0] != (i32)0u32) return 1279;
    if (r1279[1] != (i32)4294967295u32) return 1280;
    }
    { const i32x2 r1281 = op317(load_i32x2_a());
    if (r1281[0] != (i32)4294967295u32) return 1281;
    if (r1281[1] != (i32)0u32) return 1282;
    }
    { const i32x2 r1283 = op318(load_i32x2_a());
    if (r1283[0] != (i32)4294967295u32) return 1283;
    if (r1283[1] != (i32)4294967295u32) return 1284;
    }
    { const f32x4 r1285 = op319(load_f32x4_a(), load_f32x4_b());
    if (f32_bits(r1285[0]) != 1073741824u32) return 1285;
    if (f32_bits(r1285[1]) != 1071644672u32) return 1286;
    if (f32_bits(r1285[2]) != 0u32) return 1287;
    if (f32_bits(r1285[3]) != 1233125392u32) return 1288;
    }
    { const f32x4 r1289 = op320(load_f32x4_a(), load_f32x4_b());
    if (f32_bits(r1289[0]) != 1065353216u32) return 1289;
    if (f32_bits(r1289[1]) != 3234332672u32) return 1290;
    if (f32_bits(r1289[2]) != 0u32) return 1291;
    if (f32_bits(r1289[3]) != 1233125344u32) return 1292;
    }
    { const f32x4 r1293 = op321(load_f32x4_a(), load_f32x4_b());
    if (f32_bits(r1293[0]) != 1061158912u32) return 1293;
    if (f32_bits(r1293[1]) != 3239051264u32) return 1294;
    if (f32_bits(r1293[2]) != 2147483648u32) return 1295;
    if (f32_bits(r1293[3]) != 1241513984u32) return 1296;
    }
    { const f32x4 r1297 = op322(load_f32x4_a(), load_f32x4_b());
    if (f32_bits(r1297[0]) != 1077936128u32) return 1297;
    if (f32_bits(r1297[1]) != 3205496832u32) return 1298;
    if (f32_bits(r1297[2]) != 2143289344u32) return 1299;
    if (f32_bits(r1297[3]) != 1224736768u32) return 1300;
    }
    { const f32x4 r1301 = op323(load_f32x4_a());
    if (f32_bits(r1301[0]) != 3217031168u32) return 1301;
    if (f32_bits(r1301[1]) != 1074790400u32) return 1302;
    if (f32_bits(r1301[2]) != 2147483648u32) return 1303;
    if (f32_bits(r1301[3]) != 3380609024u32) return 1304;
    }
    { const i32x4 r1305 = op324(load_f32x4_a(), load_f32x4_b());
    if (r1305[0] != (i32)0u32) return 1305;
    if (r1305[1] != (i32)0u32) return 1306;
    if (r1305[2] != (i32)4294967295u32) return 1307;
    if (r1305[3] != (i32)0u32) return 1308;
    }
    { const i32x4 r1309 = op325(load_f32x4_a());
    if (r1309[0] != (i32)0u32) return 1309;
    if (r1309[1] != (i32)0u32) return 1310;
    if (r1309[2] != (i32)4294967295u32) return 1311;
    if (r1309[3] != (i32)0u32) return 1312;
    }
    { const i32x4 r1313 = op326(load_f32x4_a());
    if (r1313[0] != (i32)0u32) return 1313;
    if (r1313[1] != (i32)0u32) return 1314;
    if (r1313[2] != (i32)4294967295u32) return 1315;
    if (r1313[3] != (i32)0u32) return 1316;
    }
    { const i32x4 r1317 = op327(load_f32x4_a(), load_f32x4_b());
    if (r1317[0] != (i32)4294967295u32) return 1317;
    if (r1317[1] != (i32)4294967295u32) return 1318;
    if (r1317[2] != (i32)0u32) return 1319;
    if (r1317[3] != (i32)4294967295u32) return 1320;
    }
    { const i32x4 r1321 = op328(load_f32x4_a());
    if (r1321[0] != (i32)4294967295u32) return 1321;
    if (r1321[1] != (i32)4294967295u32) return 1322;
    if (r1321[2] != (i32)0u32) return 1323;
    if (r1321[3] != (i32)4294967295u32) return 1324;
    }
    { const i32x4 r1325 = op329(load_f32x4_a());
    if (r1325[0] != (i32)4294967295u32) return 1325;
    if (r1325[1] != (i32)4294967295u32) return 1326;
    if (r1325[2] != (i32)0u32) return 1327;
    if (r1325[3] != (i32)4294967295u32) return 1328;
    }
    { const i32x4 r1329 = op330(load_f32x4_a(), load_f32x4_b());
    if (r1329[0] != (i32)0u32) return 1329;
    if (r1329[1] != (i32)4294967295u32) return 1330;
    if (r1329[2] != (i32)0u32) return 1331;
    if (r1329[3] != (i32)0u32) return 1332;
    }
    { const i32x4 r1333 = op331(load_f32x4_a());
    if (r1333[0] != (i32)0u32) return 1333;
    if (r1333[1] != (i32)4294967295u32) return 1334;
    if (r1333[2] != (i32)0u32) return 1335;
    if (r1333[3] != (i32)0u32) return 1336;
    }
    { const i32x4 r1337 = op332(load_f32x4_a());
    if (r1337[0] != (i32)4294967295u32) return 1337;
    if (r1337[1] != (i32)0u32) return 1338;
    if (r1337[2] != (i32)0u32) return 1339;
    if (r1337[3] != (i32)4294967295u32) return 1340;
    }
    { const i32x4 r1341 = op333(load_f32x4_a(), load_f32x4_b());
    if (r1341[0] != (i32)0u32) return 1341;
    if (r1341[1] != (i32)4294967295u32) return 1342;
    if (r1341[2] != (i32)4294967295u32) return 1343;
    if (r1341[3] != (i32)0u32) return 1344;
    }
    { const i32x4 r1345 = op334(load_f32x4_a());
    if (r1345[0] != (i32)0u32) return 1345;
    if (r1345[1] != (i32)4294967295u32) return 1346;
    if (r1345[2] != (i32)4294967295u32) return 1347;
    if (r1345[3] != (i32)0u32) return 1348;
    }
    { const i32x4 r1349 = op335(load_f32x4_a());
    if (r1349[0] != (i32)4294967295u32) return 1349;
    if (r1349[1] != (i32)0u32) return 1350;
    if (r1349[2] != (i32)4294967295u32) return 1351;
    if (r1349[3] != (i32)4294967295u32) return 1352;
    }
    { const i32x4 r1353 = op336(load_f32x4_a(), load_f32x4_b());
    if (r1353[0] != (i32)4294967295u32) return 1353;
    if (r1353[1] != (i32)0u32) return 1354;
    if (r1353[2] != (i32)0u32) return 1355;
    if (r1353[3] != (i32)4294967295u32) return 1356;
    }
    { const i32x4 r1357 = op337(load_f32x4_a());
    if (r1357[0] != (i32)4294967295u32) return 1357;
    if (r1357[1] != (i32)0u32) return 1358;
    if (r1357[2] != (i32)0u32) return 1359;
    if (r1357[3] != (i32)4294967295u32) return 1360;
    }
    { const i32x4 r1361 = op338(load_f32x4_a());
    if (r1361[0] != (i32)0u32) return 1361;
    if (r1361[1] != (i32)4294967295u32) return 1362;
    if (r1361[2] != (i32)0u32) return 1363;
    if (r1361[3] != (i32)0u32) return 1364;
    }
    { const i32x4 r1365 = op339(load_f32x4_a(), load_f32x4_b());
    if (r1365[0] != (i32)4294967295u32) return 1365;
    if (r1365[1] != (i32)0u32) return 1366;
    if (r1365[2] != (i32)4294967295u32) return 1367;
    if (r1365[3] != (i32)4294967295u32) return 1368;
    }
    { const i32x4 r1369 = op340(load_f32x4_a());
    if (r1369[0] != (i32)4294967295u32) return 1369;
    if (r1369[1] != (i32)0u32) return 1370;
    if (r1369[2] != (i32)4294967295u32) return 1371;
    if (r1369[3] != (i32)4294967295u32) return 1372;
    }
    { const i32x4 r1373 = op341(load_f32x4_a());
    if (r1373[0] != (i32)0u32) return 1373;
    if (r1373[1] != (i32)4294967295u32) return 1374;
    if (r1373[2] != (i32)4294967295u32) return 1375;
    if (r1373[3] != (i32)0u32) return 1376;
    }
    { const i32x4 r1377 = op342(load_f32x4_a());
    if (r1377[0] != (i32)0u32) return 1377;
    if (r1377[1] != (i32)0u32) return 1378;
    if (r1377[2] != (i32)4294967295u32) return 1379;
    if (r1377[3] != (i32)0u32) return 1380;
    }
    { const f64x2 r1381 = op343(load_f64x2_a(), load_f64x2_b());
    if (f64_bits(r1381[0]) != 4617315517961601024u64) return 1381;
    if (f64_bits(r1381[1]) != 4620130267728707584u64) return 1382;
    }
    { const f64x2 r1383 = op344(load_f64x2_a(), load_f64x2_b());
    if (f64_bits(r1383[0]) != 4607182418800017408u64) return 1383;
    if (f64_bits(r1383[1]) != 13844346729513615360u64) return 1384;
    }
    { const f64x2 r1385 = op345(load_f64x2_a(), load_f64x2_b());
    if (f64_bits(r1385[0]) != 4618441417868443648u64) return 1385;
    if (f64_bits(r1385[1]) != 13839561654909534208u64) return 1386;
    }
    { const f64x2 r1387 = op346(load_f64x2_a(), load_f64x2_b());
    if (f64_bits(r1387[0]) != 4609434218613702656u64) return 1387;
    if (f64_bits(r1387[1]) != 13812540057145311232u64) return 1388;
    }
    { const f64x2 r1389 = op347(load_f64x2_a());
    if (f64_bits(r1389[0]) != 13837309855095848960u64) return 1389;
    if (f64_bits(r1389[1]) != 4602678819172646912u64) return 1390;
    }
    { const i64x2 r1391 = op348(load_f64x2_a(), load_f64x2_b());
    if (r1391[0] != (i64)0u64) return 1391;
    if (r1391[1] != (i64)0u64) return 1392;
    }
    { const i64x2 r1393 = op349(load_f64x2_a());
    if (r1393[0] != (i64)0u64) return 1393;
    if (r1393[1] != (i64)0u64) return 1394;
    }
    { const i64x2 r1395 = op350(load_f64x2_a());
    if (r1395[0] != (i64)0u64) return 1395;
    if (r1395[1] != (i64)0u64) return 1396;
    }
    { const i64x2 r1397 = op351(load_f64x2_a(), load_f64x2_b());
    if (r1397[0] != (i64)18446744073709551615u64) return 1397;
    if (r1397[1] != (i64)18446744073709551615u64) return 1398;
    }
    { const i64x2 r1399 = op352(load_f64x2_a());
    if (r1399[0] != (i64)18446744073709551615u64) return 1399;
    if (r1399[1] != (i64)18446744073709551615u64) return 1400;
    }
    { const i64x2 r1401 = op353(load_f64x2_a());
    if (r1401[0] != (i64)18446744073709551615u64) return 1401;
    if (r1401[1] != (i64)18446744073709551615u64) return 1402;
    }
    { const i64x2 r1403 = op354(load_f64x2_a(), load_f64x2_b());
    if (r1403[0] != (i64)0u64) return 1403;
    if (r1403[1] != (i64)18446744073709551615u64) return 1404;
    }
    { const i64x2 r1405 = op355(load_f64x2_a());
    if (r1405[0] != (i64)0u64) return 1405;
    if (r1405[1] != (i64)18446744073709551615u64) return 1406;
    }
    { const i64x2 r1407 = op356(load_f64x2_a());
    if (r1407[0] != (i64)18446744073709551615u64) return 1407;
    if (r1407[1] != (i64)0u64) return 1408;
    }
    { const i64x2 r1409 = op357(load_f64x2_a(), load_f64x2_b());
    if (r1409[0] != (i64)0u64) return 1409;
    if (r1409[1] != (i64)18446744073709551615u64) return 1410;
    }
    { const i64x2 r1411 = op358(load_f64x2_a());
    if (r1411[0] != (i64)0u64) return 1411;
    if (r1411[1] != (i64)18446744073709551615u64) return 1412;
    }
    { const i64x2 r1413 = op359(load_f64x2_a());
    if (r1413[0] != (i64)18446744073709551615u64) return 1413;
    if (r1413[1] != (i64)0u64) return 1414;
    }
    { const i64x2 r1415 = op360(load_f64x2_a(), load_f64x2_b());
    if (r1415[0] != (i64)18446744073709551615u64) return 1415;
    if (r1415[1] != (i64)0u64) return 1416;
    }
    { const i64x2 r1417 = op361(load_f64x2_a());
    if (r1417[0] != (i64)18446744073709551615u64) return 1417;
    if (r1417[1] != (i64)0u64) return 1418;
    }
    { const i64x2 r1419 = op362(load_f64x2_a());
    if (r1419[0] != (i64)0u64) return 1419;
    if (r1419[1] != (i64)18446744073709551615u64) return 1420;
    }
    { const i64x2 r1421 = op363(load_f64x2_a(), load_f64x2_b());
    if (r1421[0] != (i64)18446744073709551615u64) return 1421;
    if (r1421[1] != (i64)0u64) return 1422;
    }
    { const i64x2 r1423 = op364(load_f64x2_a());
    if (r1423[0] != (i64)18446744073709551615u64) return 1423;
    if (r1423[1] != (i64)0u64) return 1424;
    }
    { const i64x2 r1425 = op365(load_f64x2_a());
    if (r1425[0] != (i64)0u64) return 1425;
    if (r1425[1] != (i64)18446744073709551615u64) return 1426;
    }
    { const i64x2 r1427 = op366(load_f64x2_a());
    if (r1427[0] != (i64)0u64) return 1427;
    if (r1427[1] != (i64)0u64) return 1428;
    }
    { const f32x2 r1429 = op367(load_f32x2_a(), load_f32x2_b());
    if (f32_bits(r1429[0]) != 1073741824u32) return 1429;
    if (f32_bits(r1429[1]) != 1071644672u32) return 1430;
    }
    { const f32x2 r1431 = op368(load_f32x2_a(), load_f32x2_b());
    if (f32_bits(r1431[0]) != 1065353216u32) return 1431;
    if (f32_bits(r1431[1]) != 3234332672u32) return 1432;
    }
    { const f32x2 r1433 = op369(load_f32x2_a(), load_f32x2_b());
    if (f32_bits(r1433[0]) != 1061158912u32) return 1433;
    if (f32_bits(r1433[1]) != 3239051264u32) return 1434;
    }
    { const f32x2 r1435 = op370(load_f32x2_a(), load_f32x2_b());
    if (f32_bits(r1435[0]) != 1077936128u32) return 1435;
    if (f32_bits(r1435[1]) != 3205496832u32) return 1436;
    }
    { const f32x2 r1437 = op371(load_f32x2_a());
    if (f32_bits(r1437[0]) != 3217031168u32) return 1437;
    if (f32_bits(r1437[1]) != 1074790400u32) return 1438;
    }
    { const i32x2 r1439 = op372(load_f32x2_a(), load_f32x2_b());
    if (r1439[0] != (i32)0u32) return 1439;
    if (r1439[1] != (i32)0u32) return 1440;
    }
    { const i32x2 r1441 = op373(load_f32x2_a());
    if (r1441[0] != (i32)0u32) return 1441;
    if (r1441[1] != (i32)0u32) return 1442;
    }
    { const i32x2 r1443 = op374(load_f32x2_a());
    if (r1443[0] != (i32)0u32) return 1443;
    if (r1443[1] != (i32)0u32) return 1444;
    }
    { const i32x2 r1445 = op375(load_f32x2_a(), load_f32x2_b());
    if (r1445[0] != (i32)4294967295u32) return 1445;
    if (r1445[1] != (i32)4294967295u32) return 1446;
    }
    { const i32x2 r1447 = op376(load_f32x2_a());
    if (r1447[0] != (i32)4294967295u32) return 1447;
    if (r1447[1] != (i32)4294967295u32) return 1448;
    }
    { const i32x2 r1449 = op377(load_f32x2_a());
    if (r1449[0] != (i32)4294967295u32) return 1449;
    if (r1449[1] != (i32)4294967295u32) return 1450;
    }
    { const i32x2 r1451 = op378(load_f32x2_a(), load_f32x2_b());
    if (r1451[0] != (i32)0u32) return 1451;
    if (r1451[1] != (i32)4294967295u32) return 1452;
    }
    { const i32x2 r1453 = op379(load_f32x2_a());
    if (r1453[0] != (i32)0u32) return 1453;
    if (r1453[1] != (i32)4294967295u32) return 1454;
    }
    { const i32x2 r1455 = op380(load_f32x2_a());
    if (r1455[0] != (i32)4294967295u32) return 1455;
    if (r1455[1] != (i32)0u32) return 1456;
    }
    { const i32x2 r1457 = op381(load_f32x2_a(), load_f32x2_b());
    if (r1457[0] != (i32)0u32) return 1457;
    if (r1457[1] != (i32)4294967295u32) return 1458;
    }
    { const i32x2 r1459 = op382(load_f32x2_a());
    if (r1459[0] != (i32)0u32) return 1459;
    if (r1459[1] != (i32)4294967295u32) return 1460;
    }
    { const i32x2 r1461 = op383(load_f32x2_a());
    if (r1461[0] != (i32)4294967295u32) return 1461;
    if (r1461[1] != (i32)0u32) return 1462;
    }
    { const i32x2 r1463 = op384(load_f32x2_a(), load_f32x2_b());
    if (r1463[0] != (i32)4294967295u32) return 1463;
    if (r1463[1] != (i32)0u32) return 1464;
    }
    { const i32x2 r1465 = op385(load_f32x2_a());
    if (r1465[0] != (i32)4294967295u32) return 1465;
    if (r1465[1] != (i32)0u32) return 1466;
    }
    { const i32x2 r1467 = op386(load_f32x2_a());
    if (r1467[0] != (i32)0u32) return 1467;
    if (r1467[1] != (i32)4294967295u32) return 1468;
    }
    { const i32x2 r1469 = op387(load_f32x2_a(), load_f32x2_b());
    if (r1469[0] != (i32)4294967295u32) return 1469;
    if (r1469[1] != (i32)0u32) return 1470;
    }
    { const i32x2 r1471 = op388(load_f32x2_a());
    if (r1471[0] != (i32)4294967295u32) return 1471;
    if (r1471[1] != (i32)0u32) return 1472;
    }
    { const i32x2 r1473 = op389(load_f32x2_a());
    if (r1473[0] != (i32)0u32) return 1473;
    if (r1473[1] != (i32)4294967295u32) return 1474;
    }
    { const i32x2 r1475 = op390(load_f32x2_a());
    if (r1475[0] != (i32)0u32) return 1475;
    if (r1475[1] != (i32)0u32) return 1476;
    }
    return 0;
}
