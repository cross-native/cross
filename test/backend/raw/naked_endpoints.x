// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Only the low integer view is needed. The last parameter is on the stack.
[[naked, abi("sysv_abi")]]
static u32 pick(in u32 a, in u32 b "auto", u64 c, u64 d, u64 e, u64 f, u64 g) {
    register u32 answer "eax";
    $::_mov(answer, b);
    $::_ret();
    $::_mov(answer, a);
}

[[naked, abi("ms_abi")]]
static u64 fourth(f64 a, u64 b, f64 c, u64 d, u64 e) -> "auto" {
    register u64 answer "rax";
    $::_mov(answer, d);
    $::_ret();
}

[[naked, abi("odd_abi")]]
static u64 custom(u64 a, u64 b) {
    register u64 answer "r8";
    $::_mov(answer, b);
    $::_ret();
}

[[noinline, abi("ms_abi")]]
static f64 scale(f64 a, u64 b) { return a + (f64)b; }

[[naked, abi("ms_abi")]]
static f64 relay(f64 a, u64 b) {
    [[musttail]] return scale(a, b);
}

[[noinline]]
static u64 combine(u64 a, u64 b) { return a * 3u64 + b; }

// A tail jump to a private definition must pin its interface.
[[naked]]
static u64 local_jump(u64 a, u64 b) {
    [[musttail]] return combine(a, b);
}

[[naked, abi("sysv_abi"), clobber("rsi")]]
static u64 second(u64 a, u64 b) {
    register u64 answer "rax";
    $::_mov(answer, b);
    $::_ret();
}

[[naked, abi("sysv_abi")]]
static u64 prepared(u64 a, u64 b) {
    register u64 argument "rsi";
    $::_mov(argument, a);
    [[musttail]] return second(a, argument);
}

[[abi(HOST_ABI), link_name("naked_entry")]]
global i32 naked_entry() {
    if (pick(11, 17, 5, 4, 3, 2, 1) != 17u32) return 1;
    if (fourth(1.0f64, 2, 3.0f64, 19, 5) != 19u64) return 2;
    if (custom(5, 21) != 21u64) return 3;
    if (relay(2.5f64, 6) != 8.5f64) return 4;
    if (local_jump(11, 7) != 40u64) return 5;
    if (prepared(37, 2) != 37u64) return 6;
    return 0;
}
