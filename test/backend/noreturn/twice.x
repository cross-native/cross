// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef MARK_DEFINITION
[[returns_twice]]
#endif
global u32 capture(u32 *area);
[[noreturn]] global void reenter(u32 *area);

static u32 state[2];
static volatile u32 input = 71u32;

[[noinline]] global u32 measure(u32 offset) {
    u32 sample = input;
    if (capture(state) == 0u32) {
        input = 0u32;
        reenter(state);
    }
    return sample + offset;
}

global u32 test_entry() {
    return measure(13u32) - 84u32;
}
