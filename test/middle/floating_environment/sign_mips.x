// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union bits32 { f32 value; u32 bits; };
union bits64 { f64 value; u64 bits; };
static f32 from_word(in u32 bits) { union bits32 cell; cell.bits = bits; return cell.value; }
static f64 from_dword(in u64 bits) { union bits64 cell; cell.bits = bits; return cell.value; }
static u32 word(in f32 value) { union bits32 cell; cell.value = value; return cell.bits; }
static u64 dword(in f64 value) { union bits64 cell; cell.value = value; return cell.bits; }

[[noinline]] global f32 negate32(in f32 x) { return -x; }
[[noinline]] global f32 absolute32(in f32 x) { return $::fabs(x); }
[[noinline]] global f32 sign32(in f32 x, in f32 sign) { return $::copysign(x, sign); }
[[noinline]] global bool equal32(in f32 x, in f32 y) { return x == y; }
[[noinline]] global bool less32(in f32 x, in f32 y) { return x < y; }

#if !defined(SINGLE_ONLY)
[[noinline]] global f64 negate64(in f64 x) { return -x; }
[[noinline]] global f64 absolute64(in f64 x) { return $::fabs(x); }
[[noinline]] global f64 sign64(in f64 x, in f64 sign) { return $::copysign(x, sign); }
#endif

#if defined(TEST_NAKED)
#if defined(NATIVE_SIGN)
[[naked, clobber()]]
#elif defined(MISSING_NEGATE_SCRATCH)
[[naked, clobber("t0")]]
#else
[[naked, clobber("t0", "t1")]]
#endif
global f32 naked_negate(in f32 input "f12") -> "f0" {
    register f32 output "f0";
    register u32 link "ra";
    output = -input;
    $::_jr(link);
}

#if defined(NATIVE_SIGN) || defined(MISSING_ABSOLUTE_SCRATCH)
[[naked, clobber()]]
#else
[[naked, clobber("t0")]]
#endif
global f32 naked_absolute(in f32 input "f12") -> "f0" {
    register f32 output "f0";
    register u32 link "ra";
    output = $::fabs(input);
    $::_jr(link);
}
#endif

#if defined(NAN2008)
global const u32 quiet = 0xffc01234u32;
#else
global const u32 quiet = 0xff801234u32;
#endif
global const u32 operands32[] = {
#if !defined(FINITE)
    0xff801234u32, 0xffc01234u32, 0xff800000u32,
#endif
    0x80000000u32, 0x80000001u32, 0xbfa00000u32,
};
#if !defined(SINGLE_ONLY)
global const u64 operands64[] = {
#if !defined(FINITE)
    0xfff0000012345678u64, 0xfff8000012345678u64, 0xfff0000000000000u64,
#endif
    0x8000000000000000u64, 0x8000000000000001u64, 0xbff4000000000000u64,
};
#endif

static bool evaluated32() {
    for (u32 i = 0; i < sizeof(operands32) / 4u32; ++i) {
        const u32 bits = operands32[i];
        const f32 x = from_word(bits);
        if (word(negate32(x)) != (bits ^ 0x80000000u32) ||
            word(absolute32(x)) != (bits & 0x7fffffffu32) ||
            word(sign32(x, -0.0f32)) != (bits | 0x80000000u32))
            return 0;
    }
    return 1;
}
$::static_assert(evaluated32(), "f32 sign operation bits");

#if !defined(SINGLE_ONLY)
static bool evaluated64() {
    for (u32 i = 0; i < sizeof(operands64) / 8u32; ++i) {
        const u64 bits = operands64[i];
        const f64 x = from_dword(bits);
        if (dword(negate64(x)) != (bits ^ 0x8000000000000000u64) ||
            dword(absolute64(x)) != (bits & 0x7fffffffffffffffu64) ||
            dword(sign64(x, -0.0f64)) != (bits | 0x8000000000000000u64))
            return 0;
    }
    return 1;
}
$::static_assert(evaluated64(), "f64 sign operation bits");
#endif

$::static_assert(equal32(-0.0f32, 0.0f32) && less32(-1.0f32, 0.0f32), "ordered comparison");
#if !defined(FINITE)
$::static_assert(!equal32(from_word(quiet), from_word(quiet)), "quiet NaN comparison");
#endif
#if !defined(TRAPPING)
$::static_assert(less32(0.0f32, from_word(1u32)), "denormal comparison");
#endif

global u32 test_entry() {
#if defined(TRAPPING)
    u32 flush_and_invalid = 0x01000800u32;
#if defined(NAN2008)
    flush_and_invalid |= 0x000c0000u32;
#endif
    $::_ctc1(flush_and_invalid, 31);
#endif
    if (!$::runtime(evaluated32())) return 1u32;
#if !defined(SINGLE_ONLY)
    if (!$::runtime(evaluated64())) return 2u32;
#endif
    if (!$::runtime(equal32(-0.0f32, 0.0f32)) || !$::runtime(less32(-1.0f32, 0.0f32))) return 3u32;
#if !defined(FINITE)
    if ($::runtime(equal32(from_word(quiet), from_word(quiet)))) return 4u32;
#endif
#if !defined(TRAPPING)
    if (!$::runtime(less32(0.0f32, from_word(1u32)))) return 5u32;
#endif
#if defined(TEST_NAKED)
    for (u32 i = 0; i < sizeof(operands32) / 4u32; ++i) {
        const u32 bits = operands32[i];
        const f32 x = from_word(bits);
        if (word(naked_negate(x)) != (bits ^ 0x80000000u32) ||
            word(naked_absolute(x)) != (bits & 0x7fffffffu32)) return 6u32;
    }
#endif
    return 0u32;
}
