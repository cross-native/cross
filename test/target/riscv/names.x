// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, clobber("ra", "t0")]]
global uptr step(in uptr n "a0") -> "x10" {
    register uptr tmp "x5";
    $::_addi(tmp, n, 1);
    $::_addi(n, tmp, 0);
    $::_ret();
}

[[naked, clobber("x1", "x6")]]
global uptr twice(in uptr n "x10") -> "a0" {
    register uptr tmp "t1";
    $::_add(tmp, n, n);
    $::_addi(n, tmp, 0);
    $::_ret();
}

global i32 test_main() { return twice(step(20)) != 42; }
