// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if $::has_instruction($::_bc1t)
[[naked, clobber("fcsr")]]
global u32 legacy(in f32 a "f12", in f32 b "f14") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    result = 1u32;
#if $::has_instruction($::_movt)
    $::_c_eq_s(3, a, b);
    $::_bc1tl(3, done);
    $::_bc1fl(3, unequal);
#else
    $::_c_eq_s(a, b);
    $::_bc1t(done);
    $::_bc1f(unequal);
#endif
    result = 9u32;
    $::_j(done);
unequal:
    result = 2u32;
done:
    $::_bc1t(rejoin);
rejoin:
    $::_jr(link);
}
#endif

#if $::has_instruction($::_movt)
[[noinline]]
static u32 move_on_condition(in f32 a, in f32 b, in u32 alternate) {
    u32 first = 1u32;
    u32 second = 2u32;
    $::_c_eq_s(2, a, b);
    $::_movt(first, alternate, 2);
    $::_movf(second, alternate, 2);
    return first + second * 10u32;
}
#endif

#if $::has_instruction($::_bovc)
[[naked]]
global u32 overflow(in i32 a "a0", in i32 b "a1") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    result = 1u32;
    $::_bovc(a, b, done);
    $::_bnvc(b, a, ordinary);
    result = 9u32;
    $::_j(done);
ordinary:
    result = 2u32;
done:
    $::_jr(link);
}

[[naked]]
global u32 bit_test(in f64 bits "f12") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    result = 1u32;
    $::_bc1nez(bits, done);
    $::_bc1eqz(bits, even);
    result = 9u32;
    $::_j(done);
even:
    result = 2u32;
done:
    $::_jr(link);
}

[[naked]]
global u32 bit_test_single(in f32 bits "f12") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    result = 1u32;
    $::_bc1nez(bits, done);
    result = 2u32;
done:
    $::_jr(link);
}

[[noinline]]
static u32 pc_word(in u32 n) {
    uptr first;
    uptr second;
    u32 word;
    $::_addiupc(first, marker);
    $::_lapc(second, marker);
    $::_lwpc(word, marker);
marker:
    return first == second && word == *(const volatile u32 *)first && n == 7u32;
}

#ifdef TEST_WIDE
[[naked, aligned(8), clobber("a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3")]]
global u32 pc_doubleword() -> "v0" {
    register uptr address "a0";
    register u64 low "a1";
    register u64 wide "a2";
    register u32 result "v0";
    register void *link "ra";
marker:
    $::_lapc(address, marker);
    $::_lwupc(low, marker);
    $::_ldpc(wide, marker);
    result = low == (u64)*(const volatile u32 *)address &&
        wide == *(const volatile u64 *)address;
    $::_jr(link);
}

[[noinline]]
static u64 upper_immediates(in u64 base) {
    u64 result;
    $::_daui(result, base, 0x1234);
    $::_dahi(result, 5);
    $::_dati(result, 6);
    return result;
}
#endif
#endif

#ifdef TEST_CUSTOM
[[naked, clobber("fcsr")]]
global u32 custom_condition(in f32 a "f12", in f32 b "f14") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    result = 1u32;
    $::_c_eq_s(3, a, b);
    $::_ordered_branch(3, done);
    result = 2u32;
done:
    $::_jr(link);
}

[[noinline]]
static u32 custom_multiply(in u32 value) {
    u32 result;
    $::_pair_sum(result, value, value);
    return result;
}
#endif

global u32 test_entry() {
#if $::has_instruction($::_bc1t)
    if (legacy(1.0f32, 1.0f32) != 1u32 || legacy(1.0f32, 2.0f32) != 2u32)
        return 1u32;
#endif
#if $::has_instruction($::_movt)
    if (move_on_condition(1.0f32, 1.0f32, 7u32) != 27u32 ||
        move_on_condition(1.0f32, 2.0f32, 7u32) != 71u32)
        return 2u32;
#endif
#if $::has_instruction($::_bovc)
    if (overflow(2147483647i32, 1i32) != 1u32 ||
        overflow(1i32, 2147483647i32) != 1u32 || overflow(3i32, 4i32) != 2u32)
        return 3u32;
    union FloatBits { u64 integer; f64 floating; } odd;
    odd.integer = 0x3ff0000000000001u64;
    if (bit_test(0.0f64) != 2u32 || bit_test(odd.floating) != 1u32)
        return 4u32;
    union SingleBits { u32 integer; f32 floating; } single;
    single.integer = 0x3f800001u32;
    if (bit_test_single(single.floating) != 1u32 ||
        bit_test_single(1.0f32) != 2u32)
        return 5u32;
    if (!pc_word(7u32)) return 5u32;
#ifdef TEST_WIDE
    if (!pc_doubleword()) return 6u32;
    if (upper_immediates(3u64) != 0x0006000512340003u64) return 7u32;
#endif
#endif
#ifdef TEST_CUSTOM
    if (custom_multiply(17u32) != 34u32 ||
        custom_condition(1.0f32, 1.0f32) != 1u32 ||
        custom_condition(1.0f32, 2.0f32) != 2u32)
        return 8u32;
#endif
    return 0u32;
}
