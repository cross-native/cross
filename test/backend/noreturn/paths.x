// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if ARM
#define EXTRA "x19", "d8"
#elif MIPS
#define EXTRA "s3", "f20"
#else
#define EXTRA "r12", "r13"
#endif

[[naked, noreturn, clobber(EXTRA)]] global void abandon();
[[clobber(EXTRA)]] global void ordinary();
global volatile u32 pending;

global u32 branch(u32 value) {
    if (value == 0u32) abandon();
    return value - 1u32;
}

// The same registers also change on a path that returns.
global u32 both(u32 value) {
    if (value == 0u32) abandon();
    ordinary();
    return value - 1u32;
}

// The earlier call returns into a loop whose only exit cannot return.
global u32 run_first(u32 value) {
    if (value == 0u32) {
        do ordinary(); while (pending != 0u32);
        abandon();
    }
    return value - 1u32;
}

[[noreturn, clobber(EXTRA)]] global void final_step();
global void direct_tail() {
    [[musttail]] return final_step();
}

#if !ARM
[[noreturn]] global void leave();
global void pinned(u32 value) {
    if (value != 0u32) {
#if MIPS
        register volatile u32 flag "s3" = value;
#else
        register volatile u32 flag "r12d" = value;
#endif
        leave();
    }
}
#endif
