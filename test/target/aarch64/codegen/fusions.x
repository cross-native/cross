// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The AArch64 forms that compute an operation together with a single-use
// operand: madd and msub, shifted registers, bic, orn, and eon, tst and
// cmn, ubfx and sbfx, csinc, cinc, cset, and csetm, at every width, and
// operations that keep their own instruction. The expected values were
// computed independently of the compiler.

volatile u64 inputs[6] = {0x0u64, 0x1u64, 0xffffffffffffffffu64, 0x8000000000000000u64, 0x123456789abcdefu64, 0xa5a5f0f05a5a0f0fu64};
volatile u32 sink = 0u32;
[[noinline]] static void touch(in u32 v) { sink = v; }
[[noinline]] static u8 madd8(in u8 a, in u8 b, in u8 n) { return a + b * n; }
[[noinline]] static u8 msub8(in u8 a, in u8 b, in u8 n) { return a - b * n; }
[[noinline]] static u8 madd_left8(in u8 a, in u8 b, in u8 n) { return b * n + a; }
[[noinline]] static u8 bic8(in u8 a, in u8 b, in u8 n) { return a & ~b; }
[[noinline]] static u8 orn8(in u8 a, in u8 b, in u8 n) { return a | ~b; }
[[noinline]] static u8 eon8(in u8 a, in u8 b, in u8 n) { return a ^ ~b; }
[[noinline]] static u8 bic_left8(in u8 a, in u8 b, in u8 n) { return ~b & a; }
[[noinline]] static u8 add_lsl8(in u8 a, in u8 b, in u8 n) { return a + (b << 3u8); }
[[noinline]] static u8 add_lsr8(in u8 a, in u8 b, in u8 n) { return a + (b >> 3u8); }
[[noinline]] static i8 add_asr8(in i8 a, in i8 b, in i8 n) { return a + (b >> 3u8); }
[[noinline]] static u8 add_lsl_left8(in u8 a, in u8 b, in u8 n) { return (b << 5u8) + a; }
[[noinline]] static u8 sub_lsl8(in u8 a, in u8 b, in u8 n) { return a - (b << 3u8); }
[[noinline]] static u8 sub_lsr8(in u8 a, in u8 b, in u8 n) { return a - (b >> 3u8); }
[[noinline]] static i8 sub_asr8(in i8 a, in i8 b, in i8 n) { return a - (b >> 3u8); }
[[noinline]] static u8 and_lsl8(in u8 a, in u8 b, in u8 n) { return a & (b << 3u8); }
[[noinline]] static u8 and_lsr8(in u8 a, in u8 b, in u8 n) { return a & (b >> 3u8); }
[[noinline]] static i8 and_asr8(in i8 a, in i8 b, in i8 n) { return a & (b >> 3u8); }
[[noinline]] static u8 and_lsl_left8(in u8 a, in u8 b, in u8 n) { return (b << 5u8) & a; }
[[noinline]] static u8 or_lsl8(in u8 a, in u8 b, in u8 n) { return a | (b << 3u8); }
[[noinline]] static u8 or_lsr8(in u8 a, in u8 b, in u8 n) { return a | (b >> 3u8); }
[[noinline]] static i8 or_asr8(in i8 a, in i8 b, in i8 n) { return a | (b >> 3u8); }
[[noinline]] static u8 or_lsl_left8(in u8 a, in u8 b, in u8 n) { return (b << 5u8) | a; }
[[noinline]] static u8 xor_lsl8(in u8 a, in u8 b, in u8 n) { return a ^ (b << 3u8); }
[[noinline]] static u8 xor_lsr8(in u8 a, in u8 b, in u8 n) { return a ^ (b >> 3u8); }
[[noinline]] static i8 xor_asr8(in i8 a, in i8 b, in i8 n) { return a ^ (b >> 3u8); }
[[noinline]] static u8 xor_lsl_left8(in u8 a, in u8 b, in u8 n) { return (b << 5u8) ^ a; }
[[noinline]] static u8 sub_lsl_left8(in u8 a, in u8 b, in u8 n) { return (b << 3u8) - a; }
[[noinline]] static u8 ubfx8(in u8 a, in u8 b, in u8 n) { return (a >> 2u8) & 7u8; }
[[noinline]] static u8 ubfx_wide8(in u8 a, in u8 b, in u8 n) { return (a >> 4u8) & 255u8; }
[[noinline]] static i8 ubfx_signed8(in i8 a, in i8 b, in i8 n) { return (a >> 2u8) & 7i8; }
[[noinline]] static i8 and_sign8(in i8 a, in i8 b, in i8 n) { return (a >> 4u8) & -1i8; }
[[noinline]] static u8 ubfx_shifts8(in u8 a, in u8 b, in u8 n) { return (a << 2u8) >> 5u8; }
[[noinline]] static i8 sbfx8(in i8 a, in i8 b, in i8 n) { return (a << 2u8) >> 5u8; }
[[noinline]] static i8 sbfx_equal8(in i8 a, in i8 b, in i8 n) { return (a << 5u8) >> 5u8; }
[[noinline]] static u32 tst8(in u8 a, in u8 b, in u8 n) { return (a & b) != 0u8; }
[[noinline]] static u32 tst_eq8(in u8 a, in u8 b, in u8 n) { return (a & b) == 0u8; }
[[noinline]] static u32 tst_imm8(in u8 a, in u8 b, in u8 n) { return (a & 48u8) == 0u8; }
[[noinline]] static u32 tst_imm_left8(in u8 a, in u8 b, in u8 n) { return 0u8 != (48u8 & a); }
[[noinline]] static u32 tst_constant8(in u8 a, in u8 b, in u8 n) { return (a & 90u8) == 0u8; }
[[noinline]] static u32 cmn8(in u8 a, in u8 b, in u8 n) { return (a + b) == 0u8; }
[[noinline]] static u32 cmn_ne8(in u8 a, in u8 b, in u8 n) { return (a + b) != 0u8; }
[[noinline]] static u32 cmn_neg8(in u8 a, in u8 b, in u8 n) { return a == -b; }
[[noinline]] static u32 cmn_neg_left8(in u8 a, in u8 b, in u8 n) { return -b != a; }
[[noinline]] static u32 cmp_neg8(in u8 a, in u8 b, in u8 n) { return a < -b; }
[[noinline]] static u32 cmp_neg_signed8(in i8 a, in i8 b, in i8 n) { return a < -b; }
[[noinline]] static u8 csinc8(in u8 a, in u8 b, in u8 n) { return a < b ? a : n + 1u8; }
[[noinline]] static u8 csinc_true8(in u8 a, in u8 b, in u8 n) { return a < b ? n + 1u8 : a; }
[[noinline]] static u8 cinc8(in u8 a, in u8 b, in u8 n) { return a < b ? n + 1u8 : n; }
[[noinline]] static u8 cinc_false8(in u8 a, in u8 b, in u8 n) { return a < b ? n : n + 1u8; }
[[noinline]] static u8 csinc_both8(in u8 a, in u8 b, in u8 n) { return a < b ? a + 1u8 : n + 1u8; }
[[noinline]] static u8 csetm8(in u8 a, in u8 b, in u8 n) { return a < b ? 255u8 : 0u8; }
[[noinline]] static u8 csetm_false8(in u8 a, in u8 b, in u8 n) { return a < b ? 0u8 : 255u8; }
[[noinline]] static u8 cset_select8(in u8 a, in u8 b, in u8 n) { return a < b ? 1u8 : 0u8; }
[[noinline]] static u8 cset_false8(in u8 a, in u8 b, in u8 n) { return a < b ? 0u8 : 1u8; }
[[noinline]] static u8 cinc_constant8(in u8 a, in u8 b, in u8 n) { return a < b ? 5u8 : 4u8; }
[[noinline]] static u8 cinc_constant_false8(in u8 a, in u8 b, in u8 n) { return a < b ? 0u8 : 1u8; }
[[noinline]] static u8 add_lsl_immediate8(in u8 a, in u8 b, in u8 n) { return (b << 3u8) + 5u8; }
[[noinline]] static u8 add_lsl_constant8(in u8 a, in u8 b, in u8 n) { return (b << 3u8) + 91u8; }
[[noinline]] static u8 madd_constant8(in u8 a, in u8 b, in u8 n) { return b * n + 91u8; }
[[noinline]] static u8 and_lsr_constant8(in u8 a, in u8 b, in u8 n) { return (a >> 3u8) & 91u8; }
[[noinline]] static u16 madd16(in u16 a, in u16 b, in u16 n) { return a + b * n; }
[[noinline]] static u16 msub16(in u16 a, in u16 b, in u16 n) { return a - b * n; }
[[noinline]] static u16 madd_left16(in u16 a, in u16 b, in u16 n) { return b * n + a; }
[[noinline]] static u16 bic16(in u16 a, in u16 b, in u16 n) { return a & ~b; }
[[noinline]] static u16 orn16(in u16 a, in u16 b, in u16 n) { return a | ~b; }
[[noinline]] static u16 eon16(in u16 a, in u16 b, in u16 n) { return a ^ ~b; }
[[noinline]] static u16 bic_left16(in u16 a, in u16 b, in u16 n) { return ~b & a; }
[[noinline]] static u16 add_lsl16(in u16 a, in u16 b, in u16 n) { return a + (b << 3u8); }
[[noinline]] static u16 add_lsr16(in u16 a, in u16 b, in u16 n) { return a + (b >> 3u8); }
[[noinline]] static i16 add_asr16(in i16 a, in i16 b, in i16 n) { return a + (b >> 3u8); }
[[noinline]] static u16 add_lsl_left16(in u16 a, in u16 b, in u16 n) { return (b << 5u8) + a; }
[[noinline]] static u16 sub_lsl16(in u16 a, in u16 b, in u16 n) { return a - (b << 3u8); }
[[noinline]] static u16 sub_lsr16(in u16 a, in u16 b, in u16 n) { return a - (b >> 3u8); }
[[noinline]] static i16 sub_asr16(in i16 a, in i16 b, in i16 n) { return a - (b >> 3u8); }
[[noinline]] static u16 and_lsl16(in u16 a, in u16 b, in u16 n) { return a & (b << 3u8); }
[[noinline]] static u16 and_lsr16(in u16 a, in u16 b, in u16 n) { return a & (b >> 3u8); }
[[noinline]] static i16 and_asr16(in i16 a, in i16 b, in i16 n) { return a & (b >> 3u8); }
[[noinline]] static u16 and_lsl_left16(in u16 a, in u16 b, in u16 n) { return (b << 5u8) & a; }
[[noinline]] static u16 or_lsl16(in u16 a, in u16 b, in u16 n) { return a | (b << 3u8); }
[[noinline]] static u16 or_lsr16(in u16 a, in u16 b, in u16 n) { return a | (b >> 3u8); }
[[noinline]] static i16 or_asr16(in i16 a, in i16 b, in i16 n) { return a | (b >> 3u8); }
[[noinline]] static u16 or_lsl_left16(in u16 a, in u16 b, in u16 n) { return (b << 5u8) | a; }
[[noinline]] static u16 xor_lsl16(in u16 a, in u16 b, in u16 n) { return a ^ (b << 3u8); }
[[noinline]] static u16 xor_lsr16(in u16 a, in u16 b, in u16 n) { return a ^ (b >> 3u8); }
[[noinline]] static i16 xor_asr16(in i16 a, in i16 b, in i16 n) { return a ^ (b >> 3u8); }
[[noinline]] static u16 xor_lsl_left16(in u16 a, in u16 b, in u16 n) { return (b << 5u8) ^ a; }
[[noinline]] static u16 sub_lsl_left16(in u16 a, in u16 b, in u16 n) { return (b << 3u8) - a; }
[[noinline]] static u16 ubfx16(in u16 a, in u16 b, in u16 n) { return (a >> 5u8) & 511u16; }
[[noinline]] static u16 ubfx_wide16(in u16 a, in u16 b, in u16 n) { return (a >> 12u8) & 255u16; }
[[noinline]] static i16 ubfx_signed16(in i16 a, in i16 b, in i16 n) { return (a >> 5u8) & 511i16; }
[[noinline]] static i16 and_sign16(in i16 a, in i16 b, in i16 n) { return (a >> 12u8) & 255i16; }
[[noinline]] static u16 ubfx_shifts16(in u16 a, in u16 b, in u16 n) { return (a << 3u8) >> 9u8; }
[[noinline]] static i16 sbfx16(in i16 a, in i16 b, in i16 n) { return (a << 3u8) >> 9u8; }
[[noinline]] static i16 sbfx_equal16(in i16 a, in i16 b, in i16 n) { return (a << 9u8) >> 9u8; }
[[noinline]] static u32 tst16(in u16 a, in u16 b, in u16 n) { return (a & b) != 0u16; }
[[noinline]] static u32 tst_eq16(in u16 a, in u16 b, in u16 n) { return (a & b) == 0u16; }
[[noinline]] static u32 tst_imm16(in u16 a, in u16 b, in u16 n) { return (a & 4080u16) == 0u16; }
[[noinline]] static u32 tst_imm_left16(in u16 a, in u16 b, in u16 n) { return 0u16 != (4080u16 & a); }
[[noinline]] static u32 tst_constant16(in u16 a, in u16 b, in u16 n) { return (a & 4661u16) == 0u16; }
[[noinline]] static u32 cmn16(in u16 a, in u16 b, in u16 n) { return (a + b) == 0u16; }
[[noinline]] static u32 cmn_ne16(in u16 a, in u16 b, in u16 n) { return (a + b) != 0u16; }
[[noinline]] static u32 cmn_neg16(in u16 a, in u16 b, in u16 n) { return a == -b; }
[[noinline]] static u32 cmn_neg_left16(in u16 a, in u16 b, in u16 n) { return -b != a; }
[[noinline]] static u32 cmp_neg16(in u16 a, in u16 b, in u16 n) { return a < -b; }
[[noinline]] static u32 cmp_neg_signed16(in i16 a, in i16 b, in i16 n) { return a < -b; }
[[noinline]] static u16 csinc16(in u16 a, in u16 b, in u16 n) { return a < b ? a : n + 1u16; }
[[noinline]] static u16 csinc_true16(in u16 a, in u16 b, in u16 n) { return a < b ? n + 1u16 : a; }
[[noinline]] static u16 cinc16(in u16 a, in u16 b, in u16 n) { return a < b ? n + 1u16 : n; }
[[noinline]] static u16 cinc_false16(in u16 a, in u16 b, in u16 n) { return a < b ? n : n + 1u16; }
[[noinline]] static u16 csinc_both16(in u16 a, in u16 b, in u16 n) { return a < b ? a + 1u16 : n + 1u16; }
[[noinline]] static u16 csetm16(in u16 a, in u16 b, in u16 n) { return a < b ? 65535u16 : 0u16; }
[[noinline]] static u16 csetm_false16(in u16 a, in u16 b, in u16 n) { return a < b ? 0u16 : 65535u16; }
[[noinline]] static u16 cset_select16(in u16 a, in u16 b, in u16 n) { return a < b ? 1u16 : 0u16; }
[[noinline]] static u16 cset_false16(in u16 a, in u16 b, in u16 n) { return a < b ? 0u16 : 1u16; }
[[noinline]] static u16 cinc_constant16(in u16 a, in u16 b, in u16 n) { return a < b ? 5u16 : 4u16; }
[[noinline]] static u16 cinc_constant_false16(in u16 a, in u16 b, in u16 n) { return a < b ? 1792u16 : 1793u16; }
[[noinline]] static u16 add_lsl_immediate16(in u16 a, in u16 b, in u16 n) { return (b << 3u8) + 5u16; }
[[noinline]] static u16 add_lsl_constant16(in u16 a, in u16 b, in u16 n) { return (b << 3u8) + 23387u16; }
[[noinline]] static u16 madd_constant16(in u16 a, in u16 b, in u16 n) { return b * n + 23387u16; }
[[noinline]] static u16 and_lsr_constant16(in u16 a, in u16 b, in u16 n) { return (a >> 3u8) & 23387u16; }
[[noinline]] static u32 madd32(in u32 a, in u32 b, in u32 n) { return a + b * n; }
[[noinline]] static u32 msub32(in u32 a, in u32 b, in u32 n) { return a - b * n; }
[[noinline]] static u32 madd_left32(in u32 a, in u32 b, in u32 n) { return b * n + a; }
[[noinline]] static u32 bic32(in u32 a, in u32 b, in u32 n) { return a & ~b; }
[[noinline]] static u32 orn32(in u32 a, in u32 b, in u32 n) { return a | ~b; }
[[noinline]] static u32 eon32(in u32 a, in u32 b, in u32 n) { return a ^ ~b; }
[[noinline]] static u32 bic_left32(in u32 a, in u32 b, in u32 n) { return ~b & a; }
[[noinline]] static u32 add_lsl32(in u32 a, in u32 b, in u32 n) { return a + (b << 3u32); }
[[noinline]] static u32 add_lsr32(in u32 a, in u32 b, in u32 n) { return a + (b >> 3u32); }
[[noinline]] static i32 add_asr32(in i32 a, in i32 b, in i32 n) { return a + (b >> 3u32); }
[[noinline]] static u32 add_lsl_left32(in u32 a, in u32 b, in u32 n) { return (b << 5u32) + a; }
[[noinline]] static u32 sub_lsl32(in u32 a, in u32 b, in u32 n) { return a - (b << 3u32); }
[[noinline]] static u32 sub_lsr32(in u32 a, in u32 b, in u32 n) { return a - (b >> 3u32); }
[[noinline]] static i32 sub_asr32(in i32 a, in i32 b, in i32 n) { return a - (b >> 3u32); }
[[noinline]] static u32 and_lsl32(in u32 a, in u32 b, in u32 n) { return a & (b << 3u32); }
[[noinline]] static u32 and_lsr32(in u32 a, in u32 b, in u32 n) { return a & (b >> 3u32); }
[[noinline]] static i32 and_asr32(in i32 a, in i32 b, in i32 n) { return a & (b >> 3u32); }
[[noinline]] static u32 and_lsl_left32(in u32 a, in u32 b, in u32 n) { return (b << 5u32) & a; }
[[noinline]] static u32 or_lsl32(in u32 a, in u32 b, in u32 n) { return a | (b << 3u32); }
[[noinline]] static u32 or_lsr32(in u32 a, in u32 b, in u32 n) { return a | (b >> 3u32); }
[[noinline]] static i32 or_asr32(in i32 a, in i32 b, in i32 n) { return a | (b >> 3u32); }
[[noinline]] static u32 or_lsl_left32(in u32 a, in u32 b, in u32 n) { return (b << 5u32) | a; }
[[noinline]] static u32 xor_lsl32(in u32 a, in u32 b, in u32 n) { return a ^ (b << 3u32); }
[[noinline]] static u32 xor_lsr32(in u32 a, in u32 b, in u32 n) { return a ^ (b >> 3u32); }
[[noinline]] static i32 xor_asr32(in i32 a, in i32 b, in i32 n) { return a ^ (b >> 3u32); }
[[noinline]] static u32 xor_lsl_left32(in u32 a, in u32 b, in u32 n) { return (b << 5u32) ^ a; }
[[noinline]] static u32 sub_lsl_left32(in u32 a, in u32 b, in u32 n) { return (b << 3u32) - a; }
[[noinline]] static u32 ubfx32(in u32 a, in u32 b, in u32 n) { return (a >> 5u32) & 511u32; }
[[noinline]] static u32 ubfx_wide32(in u32 a, in u32 b, in u32 n) { return (a >> 28u32) & 255u32; }
[[noinline]] static i32 ubfx_signed32(in i32 a, in i32 b, in i32 n) { return (a >> 5u32) & 511i32; }
[[noinline]] static i32 and_sign32(in i32 a, in i32 b, in i32 n) { return (a >> 28u32) & 255i32; }
[[noinline]] static u32 ubfx_shifts32(in u32 a, in u32 b, in u32 n) { return (a << 17u32) >> 21u32; }
[[noinline]] static i32 sbfx32(in i32 a, in i32 b, in i32 n) { return (a << 17u32) >> 21u32; }
[[noinline]] static i32 sbfx_equal32(in i32 a, in i32 b, in i32 n) { return (a << 21u32) >> 21u32; }
[[noinline]] static u32 tst32(in u32 a, in u32 b, in u32 n) { return (a & b) != 0u32; }
[[noinline]] static u32 tst_eq32(in u32 a, in u32 b, in u32 n) { return (a & b) == 0u32; }
[[noinline]] static u32 tst_imm32(in u32 a, in u32 b, in u32 n) { return (a & 255u32) == 0u32; }
[[noinline]] static u32 tst_imm_left32(in u32 a, in u32 b, in u32 n) { return 0u32 != (255u32 & a); }
[[noinline]] static u32 tst_constant32(in u32 a, in u32 b, in u32 n) { return (a & 74565u32) == 0u32; }
[[noinline]] static u32 cmn32(in u32 a, in u32 b, in u32 n) { return (a + b) == 0u32; }
[[noinline]] static u32 cmn_ne32(in u32 a, in u32 b, in u32 n) { return (a + b) != 0u32; }
[[noinline]] static u32 cmn_neg32(in u32 a, in u32 b, in u32 n) { return a == -b; }
[[noinline]] static u32 cmn_neg_left32(in u32 a, in u32 b, in u32 n) { return -b != a; }
[[noinline]] static u32 cmp_neg32(in u32 a, in u32 b, in u32 n) { return a < -b; }
[[noinline]] static u32 cmp_neg_signed32(in i32 a, in i32 b, in i32 n) { return a < -b; }
[[noinline]] static u32 csinc32(in u32 a, in u32 b, in u32 n) { return a < b ? a : n + 1u32; }
[[noinline]] static u32 csinc_true32(in u32 a, in u32 b, in u32 n) { return a < b ? n + 1u32 : a; }
[[noinline]] static u32 cinc32(in u32 a, in u32 b, in u32 n) { return a < b ? n + 1u32 : n; }
[[noinline]] static u32 cinc_false32(in u32 a, in u32 b, in u32 n) { return a < b ? n : n + 1u32; }
[[noinline]] static u32 csinc_both32(in u32 a, in u32 b, in u32 n) { return a < b ? a + 1u32 : n + 1u32; }
[[noinline]] static u32 csetm32(in u32 a, in u32 b, in u32 n) { return a < b ? 4294967295u32 : 0u32; }
[[noinline]] static u32 csetm_false32(in u32 a, in u32 b, in u32 n) { return a < b ? 0u32 : 4294967295u32; }
[[noinline]] static u32 cset_select32(in u32 a, in u32 b, in u32 n) { return a < b ? 1u32 : 0u32; }
[[noinline]] static u32 cset_false32(in u32 a, in u32 b, in u32 n) { return a < b ? 0u32 : 1u32; }
[[noinline]] static u32 cinc_constant32(in u32 a, in u32 b, in u32 n) { return a < b ? 5u32 : 4u32; }
[[noinline]] static u32 cinc_constant_false32(in u32 a, in u32 b, in u32 n) { return a < b ? 1792u32 : 1793u32; }
[[noinline]] static u32 add_lsl_immediate32(in u32 a, in u32 b, in u32 n) { return (b << 3u32) + 5u32; }
[[noinline]] static u32 add_lsl_constant32(in u32 a, in u32 b, in u32 n) { return (b << 3u32) + 74565u32; }
[[noinline]] static u32 madd_constant32(in u32 a, in u32 b, in u32 n) { return b * n + 74565u32; }
[[noinline]] static u32 and_lsr_constant32(in u32 a, in u32 b, in u32 n) { return (a >> 3u32) & 74565u32; }
[[noinline]] static u64 madd64(in u64 a, in u64 b, in u64 n) { return a + b * n; }
[[noinline]] static u64 msub64(in u64 a, in u64 b, in u64 n) { return a - b * n; }
[[noinline]] static u64 madd_left64(in u64 a, in u64 b, in u64 n) { return b * n + a; }
[[noinline]] static u64 bic64(in u64 a, in u64 b, in u64 n) { return a & ~b; }
[[noinline]] static u64 orn64(in u64 a, in u64 b, in u64 n) { return a | ~b; }
[[noinline]] static u64 eon64(in u64 a, in u64 b, in u64 n) { return a ^ ~b; }
[[noinline]] static u64 bic_left64(in u64 a, in u64 b, in u64 n) { return ~b & a; }
[[noinline]] static u64 add_lsl64(in u64 a, in u64 b, in u64 n) { return a + (b << 3u32); }
[[noinline]] static u64 add_lsr64(in u64 a, in u64 b, in u64 n) { return a + (b >> 3u32); }
[[noinline]] static i64 add_asr64(in i64 a, in i64 b, in i64 n) { return a + (b >> 3u32); }
[[noinline]] static u64 add_lsl_left64(in u64 a, in u64 b, in u64 n) { return (b << 5u32) + a; }
[[noinline]] static u64 sub_lsl64(in u64 a, in u64 b, in u64 n) { return a - (b << 3u32); }
[[noinline]] static u64 sub_lsr64(in u64 a, in u64 b, in u64 n) { return a - (b >> 3u32); }
[[noinline]] static i64 sub_asr64(in i64 a, in i64 b, in i64 n) { return a - (b >> 3u32); }
[[noinline]] static u64 and_lsl64(in u64 a, in u64 b, in u64 n) { return a & (b << 3u32); }
[[noinline]] static u64 and_lsr64(in u64 a, in u64 b, in u64 n) { return a & (b >> 3u32); }
[[noinline]] static i64 and_asr64(in i64 a, in i64 b, in i64 n) { return a & (b >> 3u32); }
[[noinline]] static u64 and_lsl_left64(in u64 a, in u64 b, in u64 n) { return (b << 5u32) & a; }
[[noinline]] static u64 or_lsl64(in u64 a, in u64 b, in u64 n) { return a | (b << 3u32); }
[[noinline]] static u64 or_lsr64(in u64 a, in u64 b, in u64 n) { return a | (b >> 3u32); }
[[noinline]] static i64 or_asr64(in i64 a, in i64 b, in i64 n) { return a | (b >> 3u32); }
[[noinline]] static u64 or_lsl_left64(in u64 a, in u64 b, in u64 n) { return (b << 5u32) | a; }
[[noinline]] static u64 xor_lsl64(in u64 a, in u64 b, in u64 n) { return a ^ (b << 3u32); }
[[noinline]] static u64 xor_lsr64(in u64 a, in u64 b, in u64 n) { return a ^ (b >> 3u32); }
[[noinline]] static i64 xor_asr64(in i64 a, in i64 b, in i64 n) { return a ^ (b >> 3u32); }
[[noinline]] static u64 xor_lsl_left64(in u64 a, in u64 b, in u64 n) { return (b << 5u32) ^ a; }
[[noinline]] static u64 sub_lsl_left64(in u64 a, in u64 b, in u64 n) { return (b << 3u32) - a; }
[[noinline]] static u64 ubfx64(in u64 a, in u64 b, in u64 n) { return (a >> 5u32) & 511u64; }
[[noinline]] static u64 ubfx_wide64(in u64 a, in u64 b, in u64 n) { return (a >> 60u32) & 255u64; }
[[noinline]] static i64 ubfx_signed64(in i64 a, in i64 b, in i64 n) { return (a >> 5u32) & 511i64; }
[[noinline]] static i64 and_sign64(in i64 a, in i64 b, in i64 n) { return (a >> 60u32) & 255i64; }
[[noinline]] static u64 ubfx_shifts64(in u64 a, in u64 b, in u64 n) { return (a << 17u32) >> 21u32; }
[[noinline]] static i64 sbfx64(in i64 a, in i64 b, in i64 n) { return (a << 17u32) >> 21u32; }
[[noinline]] static i64 sbfx_equal64(in i64 a, in i64 b, in i64 n) { return (a << 21u32) >> 21u32; }
[[noinline]] static u32 tst64(in u64 a, in u64 b, in u64 n) { return (a & b) != 0u64; }
[[noinline]] static u32 tst_eq64(in u64 a, in u64 b, in u64 n) { return (a & b) == 0u64; }
[[noinline]] static u32 tst_imm64(in u64 a, in u64 b, in u64 n) { return (a & 65280u64) == 0u64; }
[[noinline]] static u32 tst_imm_left64(in u64 a, in u64 b, in u64 n) { return 0u64 != (65280u64 & a); }
[[noinline]] static u32 tst_constant64(in u64 a, in u64 b, in u64 n) { return (a & 4886718345u64) == 0u64; }
[[noinline]] static u32 cmn64(in u64 a, in u64 b, in u64 n) { return (a + b) == 0u64; }
[[noinline]] static u32 cmn_ne64(in u64 a, in u64 b, in u64 n) { return (a + b) != 0u64; }
[[noinline]] static u32 cmn_neg64(in u64 a, in u64 b, in u64 n) { return a == -b; }
[[noinline]] static u32 cmn_neg_left64(in u64 a, in u64 b, in u64 n) { return -b != a; }
[[noinline]] static u32 cmp_neg64(in u64 a, in u64 b, in u64 n) { return a < -b; }
[[noinline]] static u32 cmp_neg_signed64(in i64 a, in i64 b, in i64 n) { return a < -b; }
[[noinline]] static u64 csinc64(in u64 a, in u64 b, in u64 n) { return a < b ? a : n + 1u64; }
[[noinline]] static u64 csinc_true64(in u64 a, in u64 b, in u64 n) { return a < b ? n + 1u64 : a; }
[[noinline]] static u64 cinc64(in u64 a, in u64 b, in u64 n) { return a < b ? n + 1u64 : n; }
[[noinline]] static u64 cinc_false64(in u64 a, in u64 b, in u64 n) { return a < b ? n : n + 1u64; }
[[noinline]] static u64 csinc_both64(in u64 a, in u64 b, in u64 n) { return a < b ? a + 1u64 : n + 1u64; }
[[noinline]] static u64 csetm64(in u64 a, in u64 b, in u64 n) { return a < b ? 18446744073709551615u64 : 0u64; }
[[noinline]] static u64 csetm_false64(in u64 a, in u64 b, in u64 n) { return a < b ? 0u64 : 18446744073709551615u64; }
[[noinline]] static u64 cset_select64(in u64 a, in u64 b, in u64 n) { return a < b ? 1u64 : 0u64; }
[[noinline]] static u64 cset_false64(in u64 a, in u64 b, in u64 n) { return a < b ? 0u64 : 1u64; }
[[noinline]] static u64 cinc_constant64(in u64 a, in u64 b, in u64 n) { return a < b ? 5u64 : 4u64; }
[[noinline]] static u64 cinc_constant_false64(in u64 a, in u64 b, in u64 n) { return a < b ? 1792u64 : 1793u64; }
[[noinline]] static u64 add_lsl_immediate64(in u64 a, in u64 b, in u64 n) { return (b << 3u32) + 5u64; }
[[noinline]] static u64 add_lsl_constant64(in u64 a, in u64 b, in u64 n) { return (b << 3u32) + 4886718345u64; }
[[noinline]] static u64 madd_constant64(in u64 a, in u64 b, in u64 n) { return b * n + 4886718345u64; }
[[noinline]] static u64 and_lsr_constant64(in u64 a, in u64 b, in u64 n) { return (a >> 3u32) & 4886718345u64; }
[[noinline]] static u32 shift_twice32(in u32 a, in u32 b, in u32 n) {
    u32 t = b << 3u32;
    return (a + t) ^ t;
}
[[noinline]] static u32 madd_call32(in u32 a, in u32 b, in u32 n) {
    u32 t = b * n;
    touch(a);
    return a + t;
}
[[noinline]] static u32 madd_join32(in u32 a, in u32 b, in u32 n) {
    u32 t = b * n;
    u32 s = a;
    if (a > n) {
        touch(a);
        s = a ^ 1u32;
    }
    return s + t;
}
[[noinline]] static u32 tst_join32(in u32 a, in u32 b, in u32 n) {
    u32 t = a & b;
    touch(n);
    if (t == 0u32) return 7u32;
    return n;
}
[[noinline]] static i8 sbfx_narrow_shift8(in i8 a, in i8 b, in i8 n) { return b >> 3u8; }
[[noinline]] static u16 ubfx_narrow_shift16(in u16 a, in u16 b, in u16 n) { return b >> 11u8; }
[[noinline]] static u32 tst_zero8(in u8 a, in u8 b, in u8 n) { return a == 0u8; }
[[noinline]] static u32 tst_zero_signed16(in i16 a, in i16 b, in i16 n) { return a != 0i16; }
[[noinline]] static u32 tst_zero_wide32(in u32 a, in u32 b, in u32 n) { return (u64)a == 0u64; }
[[noinline]] static u64 ubfx_extend32(in u32 a, in u32 b, in u32 n) { return (u64)a >> 7u32; }
[[noinline]] static i64 sbfx_extend32(in i32 a, in i32 b, in i32 n) { return (i64)a >> 7u32; }
[[noinline]] static u64 lsr_extend_far32(in u32 a, in u32 b, in u32 n) { return (u64)a >> 40u32; }
[[noinline]] static u32 csetm_call32(in u32 a, in u32 b, in u32 n) {
    u32 m = (u32)(a < b);
    touch(n);
    return -m;
}
[[noinline]] static u64 wide_compare32(in u32 a, in u32 b, in u32 n) {
    u128 w = (u128)(a < b);
    return (u64)(w >> 64u32) * 3u64 + (u64)w;
}
[[noinline]] static u64 wide_negated32(in u32 a, in u32 b, in u32 n) {
    i128 w = -(i128)(a < b);
    return (u64)(w >> 64u32) + (u64)w;
}

const u64 expected[255][6] = {
    {0x0u64, 0x12u64, 0xffu64, 0x0u64, 0xfeu64, 0xfu64},
    {0x0u64, 0xf0u64, 0xffu64, 0x0u64, 0xe0u64, 0xfu64},
    {0x0u64, 0x12u64, 0xffu64, 0x0u64, 0xfeu64, 0xfu64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xe0u64, 0xfu64},
    {0xfeu64, 0x1u64, 0xffu64, 0x10u64, 0xffu64, 0xffu64},
    {0xfeu64, 0x1u64, 0x0u64, 0x10u64, 0x1fu64, 0xf0u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xe0u64, 0xfu64},
    {0x8u64, 0xf9u64, 0xffu64, 0x78u64, 0x67u64, 0xfu64},
    {0x0u64, 0x20u64, 0xffu64, 0x1du64, 0xf0u64, 0xfu64},
    {0x0u64, 0x0u64, 0xffu64, 0xfdu64, 0xf0u64, 0xfu64},
    {0x20u64, 0xe1u64, 0xffu64, 0xe0u64, 0xcfu64, 0xfu64},
    {0xf8u64, 0x9u64, 0xffu64, 0x88u64, 0x77u64, 0xfu64},
    {0x0u64, 0xe2u64, 0xffu64, 0xe3u64, 0xeeu64, 0xfu64},
    {0x0u64, 0x2u64, 0xffu64, 0x3u64, 0xeeu64, 0xfu64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x68u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0xe0u64, 0x0u64},
    {0x8u64, 0xf9u64, 0xffu64, 0x78u64, 0xffu64, 0xfu64},
    {0x0u64, 0x1fu64, 0xffu64, 0x1du64, 0xefu64, 0xfu64},
    {0x0u64, 0xffu64, 0xffu64, 0xfdu64, 0xefu64, 0xfu64},
    {0x20u64, 0xe1u64, 0xffu64, 0xe0u64, 0xefu64, 0xfu64},
    {0x8u64, 0xf9u64, 0xffu64, 0x78u64, 0x97u64, 0xfu64},
    {0x0u64, 0x1eu64, 0xffu64, 0x1du64, 0xeeu64, 0xfu64},
    {0x0u64, 0xfeu64, 0xffu64, 0xfdu64, 0xeeu64, 0xfu64},
    {0x20u64, 0xe1u64, 0xffu64, 0xe0u64, 0xfu64, 0xfu64},
    {0x8u64, 0xf7u64, 0x1u64, 0x78u64, 0x89u64, 0xf1u64},
    {0x0u64, 0x0u64, 0x7u64, 0x0u64, 0x3u64, 0x3u64},
    {0x0u64, 0x0u64, 0xfu64, 0x0u64, 0xeu64, 0x0u64},
    {0x0u64, 0x0u64, 0x7u64, 0x0u64, 0x3u64, 0x3u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xfeu64, 0x0u64},
    {0x0u64, 0x0u64, 0x1fu64, 0x0u64, 0x1du64, 0x1u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xfdu64, 0x1u64},
    {0x0u64, 0x1u64, 0xffu64, 0x0u64, 0xefu64, 0xfu64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x0u64},
    {0x0u64, 0x1u64, 0x10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0xf0u64, 0xffu64, 0x1u64, 0xefu64, 0xfu64},
    {0x1u64, 0xf0u64, 0xfu64, 0x1u64, 0x1u64, 0xffu64},
    {0x0u64, 0xefu64, 0x10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0x2u64, 0x10u64, 0x1u64, 0x2u64, 0x0u64},
    {0xffu64, 0xffu64, 0x0u64, 0xffu64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xffu64, 0xffu64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x5u64, 0x5u64, 0x4u64, 0x5u64, 0x4u64, 0x4u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0xdu64, 0xfdu64, 0x5u64, 0x7du64, 0x7du64, 0x5u64},
    {0x63u64, 0x53u64, 0x5bu64, 0xd3u64, 0xd3u64, 0x5bu64},
    {0x5bu64, 0x6cu64, 0x5bu64, 0x5bu64, 0x6au64, 0x5bu64},
    {0x0u64, 0x0u64, 0x1bu64, 0x0u64, 0x19u64, 0x1u64},
    {0x0u64, 0x3212u64, 0xffffu64, 0x0u64, 0xdcfeu64, 0xf0fu64},
    {0x0u64, 0xcdf0u64, 0xffffu64, 0x0u64, 0xbee0u64, 0xf0fu64},
    {0x0u64, 0x3212u64, 0xffffu64, 0x0u64, 0xdcfeu64, 0xf0fu64},
    {0x0u64, 0x0u64, 0xffffu64, 0x0u64, 0xc0e0u64, 0xf0fu64},
    {0xfffeu64, 0x1u64, 0xffffu64, 0x3210u64, 0xfdffu64, 0xffffu64},
    {0xfffeu64, 0x1u64, 0x0u64, 0x3210u64, 0x3d1fu64, 0xf0f0u64},
    {0x0u64, 0x0u64, 0xffffu64, 0x0u64, 0xc0e0u64, 0xf0fu64},
    {0x8u64, 0xfff9u64, 0xffffu64, 0x6f78u64, 0x4667u64, 0xf0fu64},
    {0x0u64, 0x2000u64, 0xffffu64, 0x19bdu64, 0xcfd0u64, 0xf0fu64},
    {0x0u64, 0x0u64, 0xffffu64, 0xf9bdu64, 0xcfd0u64, 0xf0fu64},
    {0x20u64, 0xffe1u64, 0xffffu64, 0xbde0u64, 0xafcfu64, 0xf0fu64},
    {0xfff8u64, 0x9u64, 0xffffu64, 0x9088u64, 0x5577u64, 0xf0fu64},
    {0x0u64, 0xe002u64, 0xffffu64, 0xe643u64, 0xcc0eu64, 0xf0fu64},
    {0x0u64, 0x2u64, 0xffffu64, 0x643u64, 0xcc0eu64, 0xf0fu64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x4868u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1e1u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1e1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0xc1e0u64, 0x0u64},
    {0x8u64, 0xfff9u64, 0xffffu64, 0x6f78u64, 0xfdffu64, 0xf0fu64},
    {0x0u64, 0x1fffu64, 0xffffu64, 0x19bdu64, 0xcdefu64, 0xf0fu64},
    {0x0u64, 0xffffu64, 0xffffu64, 0xf9bdu64, 0xcdefu64, 0xf0fu64},
    {0x20u64, 0xffe1u64, 0xffffu64, 0xbde0u64, 0xedefu64, 0xf0fu64},
    {0x8u64, 0xfff9u64, 0xffffu64, 0x6f78u64, 0xb597u64, 0xf0fu64},
    {0x0u64, 0x1ffeu64, 0xffffu64, 0x19bdu64, 0xcc0eu64, 0xf0fu64},
    {0x0u64, 0xfffeu64, 0xffffu64, 0xf9bdu64, 0xcc0eu64, 0xf0fu64},
    {0x20u64, 0xffe1u64, 0xffffu64, 0xbde0u64, 0x2c0fu64, 0xf0fu64},
    {0x8u64, 0xfff7u64, 0x1u64, 0x6f78u64, 0xaa89u64, 0xf0f1u64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xfu64, 0x0u64, 0xcu64, 0x0u64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xfcu64, 0x0u64},
    {0x0u64, 0x0u64, 0x3ffu64, 0x0u64, 0x337u64, 0x3cu64},
    {0x0u64, 0x0u64, 0xffffu64, 0x0u64, 0xff37u64, 0x3cu64},
    {0x0u64, 0x1u64, 0xffffu64, 0x0u64, 0xcdefu64, 0xf0fu64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x0u64},
    {0x0u64, 0x1u64, 0xf10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0xcdf0u64, 0xffffu64, 0x1u64, 0xcdefu64, 0xf0fu64},
    {0x1u64, 0xcdf0u64, 0xf0fu64, 0x1u64, 0x1u64, 0xffffu64},
    {0x0u64, 0xcdefu64, 0xf10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0x2u64, 0xf10u64, 0x1u64, 0x2u64, 0x0u64},
    {0xffffu64, 0xffffu64, 0x0u64, 0xffffu64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0xffffu64, 0x0u64, 0xffffu64, 0xffffu64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x5u64, 0x5u64, 0x4u64, 0x5u64, 0x4u64, 0x4u64},
    {0x700u64, 0x700u64, 0x701u64, 0x700u64, 0x701u64, 0x701u64},
    {0xdu64, 0xfffdu64, 0x5u64, 0x6f7du64, 0x787du64, 0x5u64},
    {0x5b63u64, 0x5b53u64, 0x5b5bu64, 0xcad3u64, 0xd3d3u64, 0x5b5bu64},
    {0x5b5bu64, 0x8d6cu64, 0x5b5bu64, 0x5b5bu64, 0x6a6au64, 0x5b5bu64},
    {0x0u64, 0x0u64, 0x1b5bu64, 0x0u64, 0x1919u64, 0x141u64},
    {0x0u64, 0x76543212u64, 0xffffffffu64, 0x0u64, 0xe405dcfeu64, 0x5a5a0f0fu64},
    {0x0u64, 0x89abcdf0u64, 0xffffffffu64, 0x0u64, 0x2f51bee0u64, 0x5a5a0f0fu64},
    {0x0u64, 0x76543212u64, 0xffffffffu64, 0x0u64, 0xe405dcfeu64, 0x5a5a0f0fu64},
    {0x0u64, 0x0u64, 0xffffffffu64, 0x0u64, 0x81a1c0e0u64, 0x5a5a0f0fu64},
    {0xfffffffeu64, 0x1u64, 0xffffffffu64, 0x76543210u64, 0xadaffdffu64, 0xffffffffu64},
    {0xfffffffeu64, 0x1u64, 0x0u64, 0x76543210u64, 0x2c0e3d1fu64, 0xa5a5f0f0u64},
    {0x0u64, 0x0u64, 0xffffffffu64, 0x0u64, 0x81a1c0e0u64, 0x5a5a0f0fu64},
    {0x8u64, 0xfffffff9u64, 0xffffffffu64, 0x4d5e6f78u64, 0x5c7c4667u64, 0x5a5a0f0fu64},
    {0x0u64, 0x20000000u64, 0xffffffffu64, 0x113579bdu64, 0x94f70fd0u64, 0x5a5a0f0fu64},
    {0x0u64, 0x0u64, 0xffffffffu64, 0xf13579bdu64, 0x94f70fd0u64, 0x5a5a0f0fu64},
    {0x20u64, 0xffffffe1u64, 0xffffffffu64, 0x3579bde0u64, 0xd4edafcfu64, 0x5a5a0f0fu64},
    {0xfffffff8u64, 0x9u64, 0xffffffffu64, 0xb2a19088u64, 0xb6db5577u64, 0x5a5a0f0fu64},
    {0x0u64, 0xe0000002u64, 0xffffffffu64, 0xeeca8643u64, 0x7e608c0eu64, 0x5a5a0f0fu64},
    {0x0u64, 0x2u64, 0xffffffffu64, 0xeca8643u64, 0x7e608c0eu64, 0x5a5a0f0fu64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x80804868u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x90b41e1u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x90b41e1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x901c1e0u64, 0x0u64},
    {0x8u64, 0xfffffff9u64, 0xffffffffu64, 0x4d5e6f78u64, 0xdbfbfdffu64, 0x5a5a0f0fu64},
    {0x0u64, 0x1fffffffu64, 0xffffffffu64, 0x113579bdu64, 0x8bebcdefu64, 0x5a5a0f0fu64},
    {0x0u64, 0xffffffffu64, 0xffffffffu64, 0xf13579bdu64, 0x8bebcdefu64, 0x5a5a0f0fu64},
    {0x20u64, 0xffffffe1u64, 0xffffffffu64, 0x3579bde0u64, 0xcbebedefu64, 0x5a5a0f0fu64},
    {0x8u64, 0xfffffff9u64, 0xffffffffu64, 0x4d5e6f78u64, 0x5b7bb597u64, 0x5a5a0f0fu64},
    {0x0u64, 0x1ffffffeu64, 0xffffffffu64, 0x113579bdu64, 0x82e08c0eu64, 0x5a5a0f0fu64},
    {0x0u64, 0xfffffffeu64, 0xffffffffu64, 0xf13579bdu64, 0x82e08c0eu64, 0x5a5a0f0fu64},
    {0x20u64, 0xffffffe1u64, 0xffffffffu64, 0x3579bde0u64, 0xc2ea2c0fu64, 0x5a5a0f0fu64},
    {0x8u64, 0xfffffff7u64, 0x1u64, 0x4d5e6f78u64, 0x4924aa89u64, 0xa5a5f0f1u64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xfu64, 0x0u64, 0x8u64, 0x5u64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xffu64, 0x0u64, 0xf8u64, 0x5u64},
    {0x0u64, 0x0u64, 0x7ffu64, 0x0u64, 0x4deu64, 0xf0u64},
    {0x0u64, 0x0u64, 0xffffffffu64, 0x0u64, 0xfffffcdeu64, 0xf0u64},
    {0x0u64, 0x1u64, 0xffffffffu64, 0x0u64, 0xfffffdefu64, 0xffffff0fu64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x0u64},
    {0x0u64, 0x1u64, 0x5a5a0f10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0x89abcdf0u64, 0xffffffffu64, 0x1u64, 0x89abcdefu64, 0x5a5a0f0fu64},
    {0x1u64, 0x89abcdf0u64, 0x5a5a0f0fu64, 0x1u64, 0x1u64, 0xffffffffu64},
    {0x0u64, 0x89abcdefu64, 0x5a5a0f10u64, 0x0u64, 0x2u64, 0x0u64},
    {0x1u64, 0x2u64, 0x5a5a0f10u64, 0x1u64, 0x2u64, 0x0u64},
    {0xffffffffu64, 0xffffffffu64, 0x0u64, 0xffffffffu64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0xffffffffu64, 0x0u64, 0xffffffffu64, 0xffffffffu64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x5u64, 0x5u64, 0x4u64, 0x5u64, 0x4u64, 0x4u64},
    {0x700u64, 0x700u64, 0x701u64, 0x700u64, 0x701u64, 0x701u64},
    {0xdu64, 0xfffffffdu64, 0x5u64, 0x4d5e6f7du64, 0xd2d0787du64, 0x5u64},
    {0x1234du64, 0x1233du64, 0x12345u64, 0x4d5f92bdu64, 0xd2d19bbdu64, 0x12345u64},
    {0x12345u64, 0x76555556u64, 0x12345u64, 0x12345u64, 0x5a5b3254u64, 0x12345u64},
    {0x0u64, 0x0u64, 0x12345u64, 0x0u64, 0x12105u64, 0x10141u64},
    {0x8000000000000000u64, 0xfedcba9876543212u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 0xa6c93657e405dcfeu64, 0xa5a5f0f05a5a0f0fu64},
    {0x8000000000000000u64, 0x123456789abcdf0u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 0x5b7d54772f51bee0u64, 0xa5a5f0f05a5a0f0fu64},
    {0x8000000000000000u64, 0xfedcba9876543212u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 0xa6c93657e405dcfeu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x0u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 0x2050781a1c0e0u64, 0xa5a5f0f05a5a0f0fu64},
    {0xfffffffffffffffeu64, 0x1u64, 0xffffffffffffffffu64, 0xfedcba9876543210u64, 0x5b7b4f6fadaffdffu64, 0xffffffffffffffffu64},
    {0xfffffffffffffffeu64, 0x1u64, 0x8000000000000000u64, 0x7edcba9876543210u64, 0x5b794a682c0e3d1fu64, 0x5a5a0f0fa5a5f0f0u64},
    {0x0u64, 0x0u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 0x2050781a1c0e0u64, 0xa5a5f0f05a5a0f0fu64},
    {0x8u64, 0xfffffffffffffff9u64, 0xffffffffffffffffu64, 0x891a2b3c4d5e6f78u64, 0x2e52ccea5c7c4667u64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x2000000000000000u64, 0xfffffffffffffffu64, 0x802468acf13579bdu64, 0x15d8038594f70fd0u64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x0u64, 0xefffffffffffffffu64, 0x802468acf13579bdu64, 0xf5d8038594f70fd0u64, 0xa5a5f0f05a5a0f0fu64},
    {0x20u64, 0xffffffffffffffe1u64, 0xffffffffffffffffu64, 0xa468acf13579bde0u64, 0xb5e16372d4edafcfu64, 0xa5a5f0f05a5a0f0fu64},
    {0xfffffffffffffff8u64, 0x9u64, 0xffffffffffffffffu64, 0x76e5d4c3b2a19088u64, 0xd3f3bde4b6db5577u64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0xe000000000000002u64, 0xefffffffffffffffu64, 0x7fdb97530eca8643u64, 0xec6e87497e608c0eu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x2u64, 0xfffffffffffffffu64, 0x7fdb97530eca8643u64, 0xc6e87497e608c0eu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x123050280804868u64, 0x0u64},
    {0x0u64, 0x1u64, 0x1000000000000000u64, 0x0u64, 0x200406090b41e1u64, 0x0u64},
    {0x0u64, 0x1u64, 0xf000000000000000u64, 0x0u64, 0x200406090b41e1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x2204030901c1e0u64, 0x0u64},
    {0x8u64, 0xfffffffffffffff9u64, 0xffffffffffffffffu64, 0x891a2b3c4d5e6f78u64, 0x2d2fc7e7dbfbfdffu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x1fffffffffffffffu64, 0xffffffffffffffffu64, 0x802468acf13579bdu64, 0x15b7ff7f8bebcdefu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0xffffffffffffffffu64, 0xffffffffffffffffu64, 0x802468acf13579bdu64, 0xf5b7ff7f8bebcdefu64, 0xa5a5f0f05a5a0f0fu64},
    {0x20u64, 0xffffffffffffffe1u64, 0xffffffffffffffffu64, 0xa468acf13579bde0u64, 0xb5bf5f6fcbebedefu64, 0xa5a5f0f05a5a0f0fu64},
    {0x8u64, 0xfffffffffffffff9u64, 0xffffffffffffffffu64, 0x891a2b3c4d5e6f78u64, 0x2c0cc2e55b7bb597u64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0x1ffffffffffffffeu64, 0xefffffffffffffffu64, 0x802468acf13579bdu64, 0x1597fb7982e08c0eu64, 0xa5a5f0f05a5a0f0fu64},
    {0x0u64, 0xfffffffffffffffeu64, 0xfffffffffffffffu64, 0x802468acf13579bdu64, 0xf597fb7982e08c0eu64, 0xa5a5f0f05a5a0f0fu64},
    {0x20u64, 0xffffffffffffffe1u64, 0xffffffffffffffffu64, 0xa468acf13579bde0u64, 0xb59d5b6cc2ea2c0fu64, 0xa5a5f0f05a5a0f0fu64},
    {0x8u64, 0xfffffffffffffff7u64, 0x1u64, 0x891a2b3c4d5e6f78u64, 0x2c0c421b4924aa89u64, 0x5a5a0f0fa5a5f0f1u64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xfu64, 0x8u64, 0x0u64, 0xau64},
    {0x0u64, 0x0u64, 0x1ffu64, 0x0u64, 0x6fu64, 0x78u64},
    {0x0u64, 0x0u64, 0xffu64, 0xf8u64, 0x0u64, 0xfau64},
    {0x0u64, 0x0u64, 0x7ffffffffffu64, 0x0u64, 0x456789abcdeu64, 0x70f05a5a0f0u64},
    {0x0u64, 0x0u64, 0xffffffffffffffffu64, 0x0u64, 0xfffffc56789abcdeu64, 0xffffff0f05a5a0f0u64},
    {0x0u64, 0x1u64, 0xffffffffffffffffu64, 0x0u64, 0xfffffd6789abcdefu64, 0xf05a5a0f0fu64},
    {0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x1u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0x1u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x1u64},
    {0x0u64, 0x1u64, 0xa5a5f0f05a5a0f10u64, 0x1u64, 0x123456789abcdefu64, 0x0u64},
    {0x8000000000000001u64, 0x123456789abcdf0u64, 0xffffffffffffffffu64, 0x8000000000000000u64, 0x2u64, 0xa5a5f0f05a5a0f0fu64},
    {0x8000000000000001u64, 0x123456789abcdf0u64, 0xa5a5f0f05a5a0f0fu64, 0x0u64, 0x2u64, 0xffffffffffffffffu64},
    {0x8000000000000000u64, 0x123456789abcdefu64, 0xa5a5f0f05a5a0f10u64, 0x1u64, 0x1u64, 0x0u64},
    {0x1u64, 0x2u64, 0xa5a5f0f05a5a0f10u64, 0x1u64, 0x123456789abcdf0u64, 0x0u64},
    {0xffffffffffffffffu64, 0xffffffffffffffffu64, 0x0u64, 0x0u64, 0xffffffffffffffffu64, 0x0u64},
    {0x0u64, 0x0u64, 0xffffffffffffffffu64, 0xffffffffffffffffu64, 0x0u64, 0xffffffffffffffffu64},
    {0x1u64, 0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64},
    {0x5u64, 0x5u64, 0x4u64, 0x4u64, 0x5u64, 0x4u64},
    {0x700u64, 0x700u64, 0x701u64, 0x701u64, 0x700u64, 0x701u64},
    {0xdu64, 0xfffffffffffffffdu64, 0x5u64, 0x91a2b3c4d5e6f7du64, 0x2d2f8782d2d0787du64, 0x5u64},
    {0x123456791u64, 0x123456781u64, 0x123456789u64, 0x91a2b3d70a3d701u64, 0x2d2f8783f615e001u64, 0x123456789u64},
    {0x8000000123456789u64, 0xfedcba999999999au64, 0x8000000123456789u64, 0x123456789u64, 0xa5a5f0f17d9f7698u64, 0x123456789u64},
    {0x0u64, 0x0u64, 0x123456789u64, 0x0u64, 0x21056189u64, 0x3414181u64},
    {0x0u64, 0x1u64, 0xffffffffu64, 0x0u64, 0x8eac3e1fu64, 0x5a5a0f0fu64},
    {0x0u64, 0x76543212u64, 0xffffffffu64, 0x0u64, 0xe405dcfeu64, 0x5a5a0f0fu64},
    {0x0u64, 0x76543212u64, 0xfffffffeu64, 0x0u64, 0xe405dcfdu64, 0x5a5a0f0fu64},
    {0x7u64, 0x89abcdefu64, 0x7u64, 0x7u64, 0x1u64, 0x7u64},
    {0x0u64, 0xffu64, 0x0u64, 0xfdu64, 0x1u64, 0x0u64},
    {0x0u64, 0x1fu64, 0x0u64, 0x19u64, 0x1u64, 0x0u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x1u64},
    {0x1u64, 0x0u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0x0u64, 0x0u64, 0x1ffffffu64, 0x0u64, 0x113579bu64, 0xb4b41eu64},
    {0x0u64, 0x0u64, 0xffffffffffffffffu64, 0x0u64, 0xffffffffff13579bu64, 0xb4b41eu64},
    {0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64, 0x0u64},
    {0xffffffffu64, 0xffffffffu64, 0x0u64, 0xffffffffu64, 0x0u64, 0x0u64},
    {0x1u64, 0x1u64, 0x0u64, 0x1u64, 0x0u64, 0x0u64},
    {0xfffffffffffffffeu64, 0xfffffffffffffffeu64, 0x0u64, 0xfffffffffffffffeu64, 0x0u64, 0x0u64}
};

[[noinline]] static u64 complement64(in u64 x) { return 0u64 - (x + 1u64); }
[[noinline]] static u32 complement32(in u32 x) { return 0u32 - (x + 1u32); }

[[noinline]] static i32 product_sum(in i32 a, in i32 b) { return a * 128 + b; }
[[noinline]] static i64 product_difference(in i64 a, in i64 b) { return a - b * 8192i64; }

global u32 test_main() {
    i32 x = (i32)inputs[2];
    i32 y = (i32)inputs[1];
    if (product_sum(x, y) != -127) return 300u32;
    if (product_difference(y, x) != 8193i64) return 301u32;
    for (u32 i = 0u32; i < 6u32; i = i + 1u32) {
        u64 a = inputs[i];
        u64 b = inputs[(i + 1u32) % 6u32];
        u64 n = inputs[(i + 3u32) % 6u32];
        if (complement64(a) != (a ^ 0xffffffffffffffffu64)) return 190u32;
        if (complement32((u32)a) != ((u32)a ^ 0xffffffffu32)) return 191u32;
        if ((u64)(u8)madd8(a, b, n) != expected[0][i]) return 1u32;
        if ((u64)(u8)msub8(a, b, n) != expected[1][i]) return 2u32;
        if ((u64)(u8)madd_left8(a, b, n) != expected[2][i]) return 3u32;
        if ((u64)(u8)bic8(a, b, n) != expected[3][i]) return 4u32;
        if ((u64)(u8)orn8(a, b, n) != expected[4][i]) return 5u32;
        if ((u64)(u8)eon8(a, b, n) != expected[5][i]) return 6u32;
        if ((u64)(u8)bic_left8(a, b, n) != expected[6][i]) return 7u32;
        if ((u64)(u8)add_lsl8(a, b, n) != expected[7][i]) return 8u32;
        if ((u64)(u8)add_lsr8(a, b, n) != expected[8][i]) return 9u32;
        if ((u64)(u8)add_asr8(a, b, n) != expected[9][i]) return 10u32;
        if ((u64)(u8)add_lsl_left8(a, b, n) != expected[10][i]) return 11u32;
        if ((u64)(u8)sub_lsl8(a, b, n) != expected[11][i]) return 12u32;
        if ((u64)(u8)sub_lsr8(a, b, n) != expected[12][i]) return 13u32;
        if ((u64)(u8)sub_asr8(a, b, n) != expected[13][i]) return 14u32;
        if ((u64)(u8)and_lsl8(a, b, n) != expected[14][i]) return 15u32;
        if ((u64)(u8)and_lsr8(a, b, n) != expected[15][i]) return 16u32;
        if ((u64)(u8)and_asr8(a, b, n) != expected[16][i]) return 17u32;
        if ((u64)(u8)and_lsl_left8(a, b, n) != expected[17][i]) return 18u32;
        if ((u64)(u8)or_lsl8(a, b, n) != expected[18][i]) return 19u32;
        if ((u64)(u8)or_lsr8(a, b, n) != expected[19][i]) return 20u32;
        if ((u64)(u8)or_asr8(a, b, n) != expected[20][i]) return 21u32;
        if ((u64)(u8)or_lsl_left8(a, b, n) != expected[21][i]) return 22u32;
        if ((u64)(u8)xor_lsl8(a, b, n) != expected[22][i]) return 23u32;
        if ((u64)(u8)xor_lsr8(a, b, n) != expected[23][i]) return 24u32;
        if ((u64)(u8)xor_asr8(a, b, n) != expected[24][i]) return 25u32;
        if ((u64)(u8)xor_lsl_left8(a, b, n) != expected[25][i]) return 26u32;
        if ((u64)(u8)sub_lsl_left8(a, b, n) != expected[26][i]) return 27u32;
        if ((u64)(u8)ubfx8(a, b, n) != expected[27][i]) return 28u32;
        if ((u64)(u8)ubfx_wide8(a, b, n) != expected[28][i]) return 29u32;
        if ((u64)(u8)ubfx_signed8(a, b, n) != expected[29][i]) return 30u32;
        if ((u64)(u8)and_sign8(a, b, n) != expected[30][i]) return 31u32;
        if ((u64)(u8)ubfx_shifts8(a, b, n) != expected[31][i]) return 32u32;
        if ((u64)(u8)sbfx8(a, b, n) != expected[32][i]) return 33u32;
        if ((u64)(u8)sbfx_equal8(a, b, n) != expected[33][i]) return 34u32;
        if ((u64)(u32)tst8(a, b, n) != expected[34][i]) return 35u32;
        if ((u64)(u32)tst_eq8(a, b, n) != expected[35][i]) return 36u32;
        if ((u64)(u32)tst_imm8(a, b, n) != expected[36][i]) return 37u32;
        if ((u64)(u32)tst_imm_left8(a, b, n) != expected[37][i]) return 38u32;
        if ((u64)(u32)tst_constant8(a, b, n) != expected[38][i]) return 39u32;
        if ((u64)(u32)cmn8(a, b, n) != expected[39][i]) return 40u32;
        if ((u64)(u32)cmn_ne8(a, b, n) != expected[40][i]) return 41u32;
        if ((u64)(u32)cmn_neg8(a, b, n) != expected[41][i]) return 42u32;
        if ((u64)(u32)cmn_neg_left8(a, b, n) != expected[42][i]) return 43u32;
        if ((u64)(u32)cmp_neg8(a, b, n) != expected[43][i]) return 44u32;
        if ((u64)(u32)cmp_neg_signed8(a, b, n) != expected[44][i]) return 45u32;
        if ((u64)(u8)csinc8(a, b, n) != expected[45][i]) return 46u32;
        if ((u64)(u8)csinc_true8(a, b, n) != expected[46][i]) return 47u32;
        if ((u64)(u8)cinc8(a, b, n) != expected[47][i]) return 48u32;
        if ((u64)(u8)cinc_false8(a, b, n) != expected[48][i]) return 49u32;
        if ((u64)(u8)csinc_both8(a, b, n) != expected[49][i]) return 50u32;
        if ((u64)(u8)csetm8(a, b, n) != expected[50][i]) return 51u32;
        if ((u64)(u8)csetm_false8(a, b, n) != expected[51][i]) return 52u32;
        if ((u64)(u8)cset_select8(a, b, n) != expected[52][i]) return 53u32;
        if ((u64)(u8)cset_false8(a, b, n) != expected[53][i]) return 54u32;
        if ((u64)(u8)cinc_constant8(a, b, n) != expected[54][i]) return 55u32;
        if ((u64)(u8)cinc_constant_false8(a, b, n) != expected[55][i]) return 56u32;
        if ((u64)(u8)add_lsl_immediate8(a, b, n) != expected[56][i]) return 57u32;
        if ((u64)(u8)add_lsl_constant8(a, b, n) != expected[57][i]) return 58u32;
        if ((u64)(u8)madd_constant8(a, b, n) != expected[58][i]) return 59u32;
        if ((u64)(u8)and_lsr_constant8(a, b, n) != expected[59][i]) return 60u32;
        if ((u64)(u16)madd16(a, b, n) != expected[60][i]) return 61u32;
        if ((u64)(u16)msub16(a, b, n) != expected[61][i]) return 62u32;
        if ((u64)(u16)madd_left16(a, b, n) != expected[62][i]) return 63u32;
        if ((u64)(u16)bic16(a, b, n) != expected[63][i]) return 64u32;
        if ((u64)(u16)orn16(a, b, n) != expected[64][i]) return 65u32;
        if ((u64)(u16)eon16(a, b, n) != expected[65][i]) return 66u32;
        if ((u64)(u16)bic_left16(a, b, n) != expected[66][i]) return 67u32;
        if ((u64)(u16)add_lsl16(a, b, n) != expected[67][i]) return 68u32;
        if ((u64)(u16)add_lsr16(a, b, n) != expected[68][i]) return 69u32;
        if ((u64)(u16)add_asr16(a, b, n) != expected[69][i]) return 70u32;
        if ((u64)(u16)add_lsl_left16(a, b, n) != expected[70][i]) return 71u32;
        if ((u64)(u16)sub_lsl16(a, b, n) != expected[71][i]) return 72u32;
        if ((u64)(u16)sub_lsr16(a, b, n) != expected[72][i]) return 73u32;
        if ((u64)(u16)sub_asr16(a, b, n) != expected[73][i]) return 74u32;
        if ((u64)(u16)and_lsl16(a, b, n) != expected[74][i]) return 75u32;
        if ((u64)(u16)and_lsr16(a, b, n) != expected[75][i]) return 76u32;
        if ((u64)(u16)and_asr16(a, b, n) != expected[76][i]) return 77u32;
        if ((u64)(u16)and_lsl_left16(a, b, n) != expected[77][i]) return 78u32;
        if ((u64)(u16)or_lsl16(a, b, n) != expected[78][i]) return 79u32;
        if ((u64)(u16)or_lsr16(a, b, n) != expected[79][i]) return 80u32;
        if ((u64)(u16)or_asr16(a, b, n) != expected[80][i]) return 81u32;
        if ((u64)(u16)or_lsl_left16(a, b, n) != expected[81][i]) return 82u32;
        if ((u64)(u16)xor_lsl16(a, b, n) != expected[82][i]) return 83u32;
        if ((u64)(u16)xor_lsr16(a, b, n) != expected[83][i]) return 84u32;
        if ((u64)(u16)xor_asr16(a, b, n) != expected[84][i]) return 85u32;
        if ((u64)(u16)xor_lsl_left16(a, b, n) != expected[85][i]) return 86u32;
        if ((u64)(u16)sub_lsl_left16(a, b, n) != expected[86][i]) return 87u32;
        if ((u64)(u16)ubfx16(a, b, n) != expected[87][i]) return 88u32;
        if ((u64)(u16)ubfx_wide16(a, b, n) != expected[88][i]) return 89u32;
        if ((u64)(u16)ubfx_signed16(a, b, n) != expected[89][i]) return 90u32;
        if ((u64)(u16)and_sign16(a, b, n) != expected[90][i]) return 91u32;
        if ((u64)(u16)ubfx_shifts16(a, b, n) != expected[91][i]) return 92u32;
        if ((u64)(u16)sbfx16(a, b, n) != expected[92][i]) return 93u32;
        if ((u64)(u16)sbfx_equal16(a, b, n) != expected[93][i]) return 94u32;
        if ((u64)(u32)tst16(a, b, n) != expected[94][i]) return 95u32;
        if ((u64)(u32)tst_eq16(a, b, n) != expected[95][i]) return 96u32;
        if ((u64)(u32)tst_imm16(a, b, n) != expected[96][i]) return 97u32;
        if ((u64)(u32)tst_imm_left16(a, b, n) != expected[97][i]) return 98u32;
        if ((u64)(u32)tst_constant16(a, b, n) != expected[98][i]) return 99u32;
        if ((u64)(u32)cmn16(a, b, n) != expected[99][i]) return 100u32;
        if ((u64)(u32)cmn_ne16(a, b, n) != expected[100][i]) return 101u32;
        if ((u64)(u32)cmn_neg16(a, b, n) != expected[101][i]) return 102u32;
        if ((u64)(u32)cmn_neg_left16(a, b, n) != expected[102][i]) return 103u32;
        if ((u64)(u32)cmp_neg16(a, b, n) != expected[103][i]) return 104u32;
        if ((u64)(u32)cmp_neg_signed16(a, b, n) != expected[104][i]) return 105u32;
        if ((u64)(u16)csinc16(a, b, n) != expected[105][i]) return 106u32;
        if ((u64)(u16)csinc_true16(a, b, n) != expected[106][i]) return 107u32;
        if ((u64)(u16)cinc16(a, b, n) != expected[107][i]) return 108u32;
        if ((u64)(u16)cinc_false16(a, b, n) != expected[108][i]) return 109u32;
        if ((u64)(u16)csinc_both16(a, b, n) != expected[109][i]) return 110u32;
        if ((u64)(u16)csetm16(a, b, n) != expected[110][i]) return 111u32;
        if ((u64)(u16)csetm_false16(a, b, n) != expected[111][i]) return 112u32;
        if ((u64)(u16)cset_select16(a, b, n) != expected[112][i]) return 113u32;
        if ((u64)(u16)cset_false16(a, b, n) != expected[113][i]) return 114u32;
        if ((u64)(u16)cinc_constant16(a, b, n) != expected[114][i]) return 115u32;
        if ((u64)(u16)cinc_constant_false16(a, b, n) != expected[115][i]) return 116u32;
        if ((u64)(u16)add_lsl_immediate16(a, b, n) != expected[116][i]) return 117u32;
        if ((u64)(u16)add_lsl_constant16(a, b, n) != expected[117][i]) return 118u32;
        if ((u64)(u16)madd_constant16(a, b, n) != expected[118][i]) return 119u32;
        if ((u64)(u16)and_lsr_constant16(a, b, n) != expected[119][i]) return 120u32;
        if ((u64)(u32)madd32(a, b, n) != expected[120][i]) return 121u32;
        if ((u64)(u32)msub32(a, b, n) != expected[121][i]) return 122u32;
        if ((u64)(u32)madd_left32(a, b, n) != expected[122][i]) return 123u32;
        if ((u64)(u32)bic32(a, b, n) != expected[123][i]) return 124u32;
        if ((u64)(u32)orn32(a, b, n) != expected[124][i]) return 125u32;
        if ((u64)(u32)eon32(a, b, n) != expected[125][i]) return 126u32;
        if ((u64)(u32)bic_left32(a, b, n) != expected[126][i]) return 127u32;
        if ((u64)(u32)add_lsl32(a, b, n) != expected[127][i]) return 128u32;
        if ((u64)(u32)add_lsr32(a, b, n) != expected[128][i]) return 129u32;
        if ((u64)(u32)add_asr32(a, b, n) != expected[129][i]) return 130u32;
        if ((u64)(u32)add_lsl_left32(a, b, n) != expected[130][i]) return 131u32;
        if ((u64)(u32)sub_lsl32(a, b, n) != expected[131][i]) return 132u32;
        if ((u64)(u32)sub_lsr32(a, b, n) != expected[132][i]) return 133u32;
        if ((u64)(u32)sub_asr32(a, b, n) != expected[133][i]) return 134u32;
        if ((u64)(u32)and_lsl32(a, b, n) != expected[134][i]) return 135u32;
        if ((u64)(u32)and_lsr32(a, b, n) != expected[135][i]) return 136u32;
        if ((u64)(u32)and_asr32(a, b, n) != expected[136][i]) return 137u32;
        if ((u64)(u32)and_lsl_left32(a, b, n) != expected[137][i]) return 138u32;
        if ((u64)(u32)or_lsl32(a, b, n) != expected[138][i]) return 139u32;
        if ((u64)(u32)or_lsr32(a, b, n) != expected[139][i]) return 140u32;
        if ((u64)(u32)or_asr32(a, b, n) != expected[140][i]) return 141u32;
        if ((u64)(u32)or_lsl_left32(a, b, n) != expected[141][i]) return 142u32;
        if ((u64)(u32)xor_lsl32(a, b, n) != expected[142][i]) return 143u32;
        if ((u64)(u32)xor_lsr32(a, b, n) != expected[143][i]) return 144u32;
        if ((u64)(u32)xor_asr32(a, b, n) != expected[144][i]) return 145u32;
        if ((u64)(u32)xor_lsl_left32(a, b, n) != expected[145][i]) return 146u32;
        if ((u64)(u32)sub_lsl_left32(a, b, n) != expected[146][i]) return 147u32;
        if ((u64)(u32)ubfx32(a, b, n) != expected[147][i]) return 148u32;
        if ((u64)(u32)ubfx_wide32(a, b, n) != expected[148][i]) return 149u32;
        if ((u64)(u32)ubfx_signed32(a, b, n) != expected[149][i]) return 150u32;
        if ((u64)(u32)and_sign32(a, b, n) != expected[150][i]) return 151u32;
        if ((u64)(u32)ubfx_shifts32(a, b, n) != expected[151][i]) return 152u32;
        if ((u64)(u32)sbfx32(a, b, n) != expected[152][i]) return 153u32;
        if ((u64)(u32)sbfx_equal32(a, b, n) != expected[153][i]) return 154u32;
        if ((u64)(u32)tst32(a, b, n) != expected[154][i]) return 155u32;
        if ((u64)(u32)tst_eq32(a, b, n) != expected[155][i]) return 156u32;
        if ((u64)(u32)tst_imm32(a, b, n) != expected[156][i]) return 157u32;
        if ((u64)(u32)tst_imm_left32(a, b, n) != expected[157][i]) return 158u32;
        if ((u64)(u32)tst_constant32(a, b, n) != expected[158][i]) return 159u32;
        if ((u64)(u32)cmn32(a, b, n) != expected[159][i]) return 160u32;
        if ((u64)(u32)cmn_ne32(a, b, n) != expected[160][i]) return 161u32;
        if ((u64)(u32)cmn_neg32(a, b, n) != expected[161][i]) return 162u32;
        if ((u64)(u32)cmn_neg_left32(a, b, n) != expected[162][i]) return 163u32;
        if ((u64)(u32)cmp_neg32(a, b, n) != expected[163][i]) return 164u32;
        if ((u64)(u32)cmp_neg_signed32(a, b, n) != expected[164][i]) return 165u32;
        if ((u64)(u32)csinc32(a, b, n) != expected[165][i]) return 166u32;
        if ((u64)(u32)csinc_true32(a, b, n) != expected[166][i]) return 167u32;
        if ((u64)(u32)cinc32(a, b, n) != expected[167][i]) return 168u32;
        if ((u64)(u32)cinc_false32(a, b, n) != expected[168][i]) return 169u32;
        if ((u64)(u32)csinc_both32(a, b, n) != expected[169][i]) return 170u32;
        if ((u64)(u32)csetm32(a, b, n) != expected[170][i]) return 171u32;
        if ((u64)(u32)csetm_false32(a, b, n) != expected[171][i]) return 172u32;
        if ((u64)(u32)cset_select32(a, b, n) != expected[172][i]) return 173u32;
        if ((u64)(u32)cset_false32(a, b, n) != expected[173][i]) return 174u32;
        if ((u64)(u32)cinc_constant32(a, b, n) != expected[174][i]) return 175u32;
        if ((u64)(u32)cinc_constant_false32(a, b, n) != expected[175][i]) return 176u32;
        if ((u64)(u32)add_lsl_immediate32(a, b, n) != expected[176][i]) return 177u32;
        if ((u64)(u32)add_lsl_constant32(a, b, n) != expected[177][i]) return 178u32;
        if ((u64)(u32)madd_constant32(a, b, n) != expected[178][i]) return 179u32;
        if ((u64)(u32)and_lsr_constant32(a, b, n) != expected[179][i]) return 180u32;
        if ((u64)(u64)madd64(a, b, n) != expected[180][i]) return 181u32;
        if ((u64)(u64)msub64(a, b, n) != expected[181][i]) return 182u32;
        if ((u64)(u64)madd_left64(a, b, n) != expected[182][i]) return 183u32;
        if ((u64)(u64)bic64(a, b, n) != expected[183][i]) return 184u32;
        if ((u64)(u64)orn64(a, b, n) != expected[184][i]) return 185u32;
        if ((u64)(u64)eon64(a, b, n) != expected[185][i]) return 186u32;
        if ((u64)(u64)bic_left64(a, b, n) != expected[186][i]) return 187u32;
        if ((u64)(u64)add_lsl64(a, b, n) != expected[187][i]) return 188u32;
        if ((u64)(u64)add_lsr64(a, b, n) != expected[188][i]) return 189u32;
        if ((u64)(u64)add_asr64(a, b, n) != expected[189][i]) return 190u32;
        if ((u64)(u64)add_lsl_left64(a, b, n) != expected[190][i]) return 191u32;
        if ((u64)(u64)sub_lsl64(a, b, n) != expected[191][i]) return 192u32;
        if ((u64)(u64)sub_lsr64(a, b, n) != expected[192][i]) return 193u32;
        if ((u64)(u64)sub_asr64(a, b, n) != expected[193][i]) return 194u32;
        if ((u64)(u64)and_lsl64(a, b, n) != expected[194][i]) return 195u32;
        if ((u64)(u64)and_lsr64(a, b, n) != expected[195][i]) return 196u32;
        if ((u64)(u64)and_asr64(a, b, n) != expected[196][i]) return 197u32;
        if ((u64)(u64)and_lsl_left64(a, b, n) != expected[197][i]) return 198u32;
        if ((u64)(u64)or_lsl64(a, b, n) != expected[198][i]) return 199u32;
        if ((u64)(u64)or_lsr64(a, b, n) != expected[199][i]) return 200u32;
        if ((u64)(u64)or_asr64(a, b, n) != expected[200][i]) return 201u32;
        if ((u64)(u64)or_lsl_left64(a, b, n) != expected[201][i]) return 202u32;
        if ((u64)(u64)xor_lsl64(a, b, n) != expected[202][i]) return 203u32;
        if ((u64)(u64)xor_lsr64(a, b, n) != expected[203][i]) return 204u32;
        if ((u64)(u64)xor_asr64(a, b, n) != expected[204][i]) return 205u32;
        if ((u64)(u64)xor_lsl_left64(a, b, n) != expected[205][i]) return 206u32;
        if ((u64)(u64)sub_lsl_left64(a, b, n) != expected[206][i]) return 207u32;
        if ((u64)(u64)ubfx64(a, b, n) != expected[207][i]) return 208u32;
        if ((u64)(u64)ubfx_wide64(a, b, n) != expected[208][i]) return 209u32;
        if ((u64)(u64)ubfx_signed64(a, b, n) != expected[209][i]) return 210u32;
        if ((u64)(u64)and_sign64(a, b, n) != expected[210][i]) return 211u32;
        if ((u64)(u64)ubfx_shifts64(a, b, n) != expected[211][i]) return 212u32;
        if ((u64)(u64)sbfx64(a, b, n) != expected[212][i]) return 213u32;
        if ((u64)(u64)sbfx_equal64(a, b, n) != expected[213][i]) return 214u32;
        if ((u64)(u32)tst64(a, b, n) != expected[214][i]) return 215u32;
        if ((u64)(u32)tst_eq64(a, b, n) != expected[215][i]) return 216u32;
        if ((u64)(u32)tst_imm64(a, b, n) != expected[216][i]) return 217u32;
        if ((u64)(u32)tst_imm_left64(a, b, n) != expected[217][i]) return 218u32;
        if ((u64)(u32)tst_constant64(a, b, n) != expected[218][i]) return 219u32;
        if ((u64)(u32)cmn64(a, b, n) != expected[219][i]) return 220u32;
        if ((u64)(u32)cmn_ne64(a, b, n) != expected[220][i]) return 221u32;
        if ((u64)(u32)cmn_neg64(a, b, n) != expected[221][i]) return 222u32;
        if ((u64)(u32)cmn_neg_left64(a, b, n) != expected[222][i]) return 223u32;
        if ((u64)(u32)cmp_neg64(a, b, n) != expected[223][i]) return 224u32;
        if ((u64)(u32)cmp_neg_signed64(a, b, n) != expected[224][i]) return 225u32;
        if ((u64)(u64)csinc64(a, b, n) != expected[225][i]) return 226u32;
        if ((u64)(u64)csinc_true64(a, b, n) != expected[226][i]) return 227u32;
        if ((u64)(u64)cinc64(a, b, n) != expected[227][i]) return 228u32;
        if ((u64)(u64)cinc_false64(a, b, n) != expected[228][i]) return 229u32;
        if ((u64)(u64)csinc_both64(a, b, n) != expected[229][i]) return 230u32;
        if ((u64)(u64)csetm64(a, b, n) != expected[230][i]) return 231u32;
        if ((u64)(u64)csetm_false64(a, b, n) != expected[231][i]) return 232u32;
        if ((u64)(u64)cset_select64(a, b, n) != expected[232][i]) return 233u32;
        if ((u64)(u64)cset_false64(a, b, n) != expected[233][i]) return 234u32;
        if ((u64)(u64)cinc_constant64(a, b, n) != expected[234][i]) return 235u32;
        if ((u64)(u64)cinc_constant_false64(a, b, n) != expected[235][i]) return 236u32;
        if ((u64)(u64)add_lsl_immediate64(a, b, n) != expected[236][i]) return 237u32;
        if ((u64)(u64)add_lsl_constant64(a, b, n) != expected[237][i]) return 238u32;
        if ((u64)(u64)madd_constant64(a, b, n) != expected[238][i]) return 239u32;
        if ((u64)(u64)and_lsr_constant64(a, b, n) != expected[239][i]) return 240u32;
        if ((u64)(u32)shift_twice32(a, b, n) != expected[240][i]) return 241u32;
        if ((u64)(u32)madd_call32(a, b, n) != expected[241][i]) return 242u32;
        if ((u64)(u32)madd_join32(a, b, n) != expected[242][i]) return 243u32;
        if ((u64)(u32)tst_join32(a, b, n) != expected[243][i]) return 244u32;
        if ((u64)(u8)sbfx_narrow_shift8(a, b, n) != expected[244][i]) return 245u32;
        if ((u64)(u16)ubfx_narrow_shift16(a, b, n) != expected[245][i]) return 246u32;
        if ((u64)(u32)tst_zero8(a, b, n) != expected[246][i]) return 247u32;
        if ((u64)(u32)tst_zero_signed16(a, b, n) != expected[247][i]) return 248u32;
        if ((u64)(u32)tst_zero_wide32(a, b, n) != expected[248][i]) return 249u32;
        if ((u64)(u64)ubfx_extend32(a, b, n) != expected[249][i]) return 250u32;
        if ((u64)(u64)sbfx_extend32(a, b, n) != expected[250][i]) return 251u32;
        if ((u64)(u64)lsr_extend_far32(a, b, n) != expected[251][i]) return 252u32;
        if ((u64)(u32)csetm_call32(a, b, n) != expected[252][i]) return 253u32;
        if ((u64)(u64)wide_compare32(a, b, n) != expected[253][i]) return 254u32;
        if ((u64)(u64)wide_negated32(a, b, n) != expected[254][i]) return 255u32;
    }
    return 0u32;
}
