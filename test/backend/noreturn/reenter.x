// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef MARK_DEFINITION
[[returns_twice]]
#endif
[[naked, clobber("memory")]]
global u32 capture(in u32 *area "a0") {
    register uptr top "sp";
    register uptr link "ra";
    register u32 status "v0";
    area[0] = top;
    area[1] = link;
    status = 0u32;
    goto (label)link;
}

// Reenter the same frame. Its saved registers are still intact.
[[naked, clobber("ra", "v0", "v1", "a1", "a2")]]
global void reenter(in u32 *area "a0") {
    register uptr top "sp";
    register uptr link "ra";
    register u32 status "v0";
    register u32 scratch "v1";
    register u32 arg "a1";
    register u32 next "a2";
    top = area[0];
    link = area[1];
    scratch = 0u32;
    arg = 0u32;
    next = 0u32;
    status = 1u32;
    goto (label)link;
}
