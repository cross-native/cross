// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct row {
    uptr start;
    uptr end;
    uptr frame;
    iptr ra;
};

const struct row frames_begin[];
const struct row frames_end[];
static volatile uptr expected[3];
static volatile uptr functions[3];

[[noinline, runtime_only]]
static u32 walk(uptr pc, uptr sp) {
    for (u32 i = 0; i < 3; ++i) {
        const struct row *entry = frames_begin;
        while (entry != frames_end && !(entry->start <= pc && pc < entry->end)) ++entry;
        if (entry == frames_end || entry->start != functions[i]) return 10u32 + i;
        if (entry->ra >= 0) return 20u32 + i;
        sp += entry->frame;
        pc = *(const uptr *)(sp + (uptr)entry->ra);
        if (pc != expected[i]) return 30u32 + i;
    }
    return 0u32;
}

[[noinline, runtime_only]]
global u32 inner() {
    functions[0] = (uptr)&inner;
    expected[0] = $::return_address();
    return walk((uptr)&inner, $::stack_address());
}

[[noinline, runtime_only]]
global u32 middle() {
    functions[1] = (uptr)&middle;
    expected[1] = $::return_address();
    return inner();
}

[[noinline, runtime_only]]
global u32 outer() {
    functions[2] = (uptr)&outer;
    expected[2] = $::return_address();
    return middle();
}

global u32 unused_frame() { return 42u32; }
