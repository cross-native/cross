// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 source;

[[noinline]]
static u16 read_meter() {
    u32 old = source;
    source = old + 181u32;
    return (u16)old;
}

static u16 remainder(in u16 modulus) {
    return (u16)(read_meter() % modulus);
}

static i16 distance(in i16 half) {
    return (i16)((i32)remainder((u16)(half * 2 + 1)) - half);
}

[[noinline]]
global u32 examine(in u32 limit, in u16 bias) {
    u32 result = 0u32;
    for (u32 i = 0u32; i != limit; ++i) {
        const u16 small = (u16)distance(52);
        const u16 large = (u16)distance(85);
        const u16 tail = remainder(bias);
        result = result * 33u32 + (u32)small + (u32)large + (u32)tail;
    }
    return result;
}

global u32 test_entry() {
    source = 45012u32;
    return examine(11u32, 9u16) != 2717927233u32 || source != 50985u32;
}
