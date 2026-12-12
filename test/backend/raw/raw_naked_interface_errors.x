// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if RAW_INTERFACE_ERROR == 0
[[abi("sysv_abi")]] u64 produce() -> "rdx";
[[naked, abi("sysv_abi")]]
global u64 wrong_result() {
    [[musttail]] return produce();
}
#elif RAW_INTERFACE_ERROR == 1
[[naked, abi("ms_abi")]]
global u64 fifth(u64 a, u64 b, u64 c, u64 d, u64 value) {
    register u64 result "rax";
    $::_mov(result, value);
    $::_ret();
}
#elif RAW_INTERFACE_ERROR == 2
[[naked("bad")]]
global void raw_bad_attribute() {
    $::_ret();
}
#elif RAW_INTERFACE_ERROR == 3
[[abi("sysv_abi")]] void accept(u64 a);
[[naked, abi("sysv_abi")]]
global void wrong_register(u64 a, u64 b) {
    [[musttail]] return accept(b);
}
#elif RAW_INTERFACE_ERROR == 4
[[abi("ms_abi")]] void needs_home();
[[naked, abi("sysv_abi")]]
global void no_home() {
    [[musttail]] return needs_home();
}
#elif RAW_INTERFACE_ERROR == 5
[[abi("sysv_abi")]] global void shifted(u64 a);
[[naked, abi("sysv_abi")]]
global void shifted(u64 a "rsi") {
    $::_ret();
}
#elif RAW_INTERFACE_ERROR == 6
[[abi("sysv_abi")]] void take_word(u64 a);
[[naked, abi("sysv_abi")]]
global void arithmetic(u64 a) {
    [[musttail]] return take_word(a + 1u64);
}
#elif RAW_INTERFACE_ERROR == 7
[[abi("sysv_abi")]] u64 variadic(u64 a, ...);
[[naked, abi("sysv_abi")]]
global u64 no_count(u64 a) {
    [[musttail]] return variadic(a);
}
#elif RAW_INTERFACE_ERROR == 8
[[abi("ms_abi")]] u64 stack_arg(u64 a, u64 b, u64 c, u64 d, u64 fifth);
[[naked, abi("ms_abi")]]
global u64 forward(u64 a, u64 b, u64 c, u64 d, u64 e) {
    [[musttail]] return stack_arg(a, b, c, d, e);
}
#elif RAW_INTERFACE_ERROR == 9
[[abi("ms_abi")]] u64 duplicated(f64 a "xmm0", ...);
[[naked, abi("ms_abi")]]
global u64 no_copy(f64 a) {
    [[musttail]] return duplicated(a);
}
#endif
