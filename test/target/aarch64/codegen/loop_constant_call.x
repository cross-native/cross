// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
static u32 step(in u32 state, in u32 input) {
    return (state >> 9) ^ (input + state);
}

[[noinline, runtime_only]]
global u32 fold(in const u32 *data, in uptr count, in u32 state) {
    u32 sum = 0u32;
    for (uptr i = 0; i < count; ++i) {
        state = step(state, data[i]);
        sum = (sum + state) * 0x12000du32;
    }
    return sum;
}

global u32 test_main() {
    u32 data[3] = {17u32, 333u32, 2u32};
    if (fold(data, 0, 0x199u32) != 0u32) return 1u32;
    if (fold(data, 1, 0x199u32) != 502535586u32) return 2u32;
    if (fold(data, 3, 0x199u32) != 4081607577u32) return 3u32;
    return 0u32;
}
