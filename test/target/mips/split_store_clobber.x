// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Override the weak step in split_store.x. Dirty the volatile registers
// before returning the same result as the ordinary implementation.
[[naked, clobber("v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3",
                 "t4", "t5", "t6", "t7", "t8", "t9")]]
global u32 step(in u32 x "a0") -> "v0" {
    register u32 result "v0";
    register void *link "ra";
    register u32 v1 "v1", a1 "a1", a2 "a2", a3 "a3";
    register u32 t0 "t0", t1 "t1", t2 "t2", t3 "t3";
    register u32 t4 "t4", t5 "t5", t6 "t6", t7 "t7", t8 "t8", t9 "t9";
    $::_sll(result, x, 1);
    $::_addu(result, result, x);
    $::_addiu(result, result, 7);
    v1 = 1;
    x = 2;
    a1 = 3;
    a2 = 4;
    a3 = 5;
    t0 = 6;
    t1 = 7;
    t2 = 8;
    t3 = 9;
    t4 = 10;
    t5 = 11;
    t6 = 12;
    t7 = 13;
    t8 = 14;
    t9 = 15;
    $::_jr(link);
}
