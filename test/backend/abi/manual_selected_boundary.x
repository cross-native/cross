// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f64 (*ordered_interface)(in f80 base "st1", in f64 scale "st0",
                                  out f80 extra "st0") -> "st1";

[[noinline]]
global f64 ordered_result(in f80 base "st1", in f64 scale "st0",
                          out f80 extra "st0") -> "st1" {
    extra = base + 0.5f80;
    return (f64)base * scale;
}

[[noinline]]
global u64 addressed(in u64 base "*r8", inout u64 state "*r11",
                     out u64 mirror "*r10") -> "*r9" {
    mirror = base + state;
    state += 7u64;
    return mirror * 3u64;
}

[[noinline, stack_cleanup("callee")]]
global u64 pop_argument(in u64 value "push=>discard", in u64 scale "r10") -> "rax" {
    return value * scale;
}

[[noinline]]
static u64 live_stack(u64 count, u64 value) {
    stack volatile u64 words[count];
    words[count - 1u64] = value + 2u64;
    u64 product = pop_argument(value, 3u64);
    u64 second = pop_argument(value + 1u64, 5u64);
    return product + second + words[count - 1u64];
}

struct three_bytes { u8 first; u8 second; u8 third; };

[[noinline]]
global u8 adjacent_stack(in u8 guard "stack+3",
                         inout struct three_bytes value "stack+0") -> "al" {
    value.first += guard;
    value.third += guard;
    return guard;
}

[[noinline]]
global void stack_float_out(inout f80 value "stack=>*r10", in u64 increment "r11") {
    value += (f80)increment;
}

ordered_interface selected_result_target = ordered_result;
volatile u64 selected_boundary_input = 5u64;

[[abi("sysv_abi")]]
global i32 manual_selected_boundary_entry() {
    u64 input = selected_boundary_input;
    f80 extra = 0.0f80;
    f64 result = selected_result_target((f80)input, 2.5, extra);
    if (result != 12.5 || extra != 5.5f80) return 1;

    u64 state = 4u64;
    u64 mirror = 0u64;
    u64 total = addressed(input, state, mirror);
    if (state != 11u64 || mirror != 9u64 || total != 27u64) return 2;

    if (live_stack(3u64, input) != 52u64) return 3;

    struct three_bytes bytes;
    bytes.first = 1u8;
    bytes.second = 2u8;
    bytes.third = 3u8;
    if (adjacent_stack((u8)input, bytes) != 5u8 ||
        bytes.first != 6u8 || bytes.second != 2u8 || bytes.third != 8u8) return 4;

    f80 extended = 0.5f80;
    stack_float_out(extended, input);
    if (extended != 5.5f80) return 5;
    return 0;
}
