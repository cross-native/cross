// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// FRE reuses the address passed to set on the second return from
// checkpoint. Its spill home must survive the argument to drive.
struct State { uptr sp, ra, fp; };
static struct State saved;
static volatile u32 marker[2], index;

[[naked, noinline, returns_twice, clobber("memory")]]
static u32 checkpoint(in struct State *state "a0") -> "v0" {
    register uptr sp "sp";
    register uptr ra "ra";
    register uptr fp "fp";
    register u32 result "v0";
    state->sp = sp;
    state->ra = ra;
    state->fp = fp;
    result = 0u32;
    goto (label)ra;
}

[[naked, noinline, noreturn, clobber("ra", "v0")]]
static void resume(in struct State *state "a0") {
    register uptr sp "sp";
    register uptr ra "ra";
    register uptr fp "fp";
    register u32 result "v0";
    sp = state->sp;
    ra = state->ra;
    fp = state->fp;
    result = 9u32;
    goto (label)ra;
}

[[noinline]] static void drive(in u32 value) {
    marker[0] = value;
    resume(&saved);
}
[[noinline]] static void set(volatile u32 *p) { *p = 5u32; }

global u32 test_entry() {
    set(marker);
    if (checkpoint(&saved) == 0u32) {
        drive(6u32);
        return 1u32;
    }
    return marker[index] != 6u32;
}
