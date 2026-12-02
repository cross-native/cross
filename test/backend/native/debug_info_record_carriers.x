// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Four { u32 first; u32 second; u32 third; u32 fourth; };
global volatile u32 measured;

[[runtime_only, noinline]] global struct Four make_four(in u32 seed) {
    struct Four record = {seed + 10u32, seed + 20u32, seed + 30u32, seed + 40u32};
    return record;
}

[[runtime_only, noinline]] global u32 take_four(in u32 seed) {
    struct Four result = make_four(seed);
    measured = result.second + result.fourth;
    return measured;
}
