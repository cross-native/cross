// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 observed;
static volatile u32 effect;

[[noinline, runtime_only]] global u32 noise(in u32 control) {
    effect = control + 7u32;
    return effect;
}

[[noinline, runtime_only]] global u32 sample(in u32 input, in u32 control) {
    observed = input;
    u32 tick = noise(control);
    effect = tick + 5u32;
    return tick;
}

