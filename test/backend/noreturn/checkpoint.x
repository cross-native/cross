// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, clobber("memory")]]
global u32 checkpoint(in u32 *slot "a0") -> "v0" {
    register uptr stack_top "sp";
    register uptr link "ra";
    register u32 first "s2";
    register u32 second "s5";
    register f32 real "f20";
    register u32 result "v0";
    slot[0] = stack_top;
    slot[1] = (u32)link;
    slot[2] = first;
    slot[3] = second;
    *(f32 *)&slot[4] = real;
    result = 0u32;
    goto (label)link;
}
