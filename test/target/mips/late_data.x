// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u32 rotate_sum(in u32 x, in u32 y, in u32 count) {
    return $::rotr(x + y, count);
}

[[noinline]]
global i32 quotient_sum(in i32 x, in i32 y) {
    return x / y + x % y;
}

[[noinline]]
global u32 ordered(in f64 x, in f64 y) {
    if (x > y) return 5u32;
    if (!x) return 7u32;
    return 9u32;
}

global i16 samples[4];
global i16 distant[40002];

[[noinline]]
global i16* far_cell() {
    return &distant[40001u32];
}

[[noinline]]
global i32 read_sample(in u32 i) {
    return (i32)samples[i];
}

#if $::has_instruction($::_addu)
[[noinline]]
global u32 retained_field(in u32 initial, in u32 source, in u32 condition) {
    u32 result = initial;
#if $::has_instruction($::_ins)
    $::_ins(result, source, 8, 8);
#elif $::has_instruction($::_movn)
    $::_movn(result, source, condition);
#else
    $::_addu(result, initial, source);
#endif
    return result ^ initial ^ condition;
}
#endif

global u32 test_entry() {
#if $::has_instruction($::_addu)
#if $::has_instruction($::_ins)
    if (retained_field(0x12345678u32, 0xabu32, 1u32) != 0xfd01u32) return 6u32;
#elif $::has_instruction($::_movn)
    if (retained_field(7u32, 3u32, 1u32) != 5u32 ||
        retained_field(7u32, 3u32, 0u32) != 0u32) return 6u32;
#else
    if (retained_field(7u32, 3u32, 1u32) != 12u32) return 6u32;
#endif
#endif
    if (rotate_sum(0x80000000u32, 1u32, 1u32) != 0xc0000000u32) return 1u32;
    if (quotient_sum(-31i32, 7i32) != -7i32) return 2u32;
    if (ordered(3.5f64, 1.0f64) != 5u32 || ordered(-0.0f64, 2.0f64) != 7u32)
        return 3u32;
    samples[2u32] = -321i16;
    if (read_sample(2u32) != -321i32) return 4u32;
    *far_cell() = 123i16;
    if (distant[40001u32] != 123i16) return 5u32;
    return 0u32;
}
