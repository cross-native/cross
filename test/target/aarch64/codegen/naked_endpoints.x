// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("aapcs64")]] {
    [[naked]]
    static u32 select_word(u32 a, u32 b "auto", u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 stack_arg) {
        a = b;
        $::_ret();
        a = c;
    }

    [[naked]]
    static f64 select_double(f64 a, f64 b) {
        a = b;
        $::_ret();
    }

    [[noinline]]
    static u64 add(u64 a, u64 b) { return a + b; }

    [[naked, clobber("x1")]]
    static u64 relay(u64 a "x0", u64 b) {
        b = 17u64;
        [[musttail]] return add(a, b);
    }
}

[[naked, clobber()]]
static u64 near_target(u64 a "x16") -> "x0" {
    register u64 result "x0";
    result = a;
    $::_ret();
}

[[naked, clobber()]]
static u64 near_jump(u64 a "x16") -> "x0" {
    [[musttail]] return near_target(a);
}

static volatile u64 seed = 25u64;

global i32 test_main() {
    if (select_word(1, 37, 3, 4, 5, 6, 7, 8, 9) != 37u32) return 1;
    if (select_double(1.0f64, 9.5f64) != 9.5f64) return 2;
    if (relay(seed, 1) != 42u64) return 3;
    if (near_jump(71) != 71u64) return 4;
    return 0;
}
