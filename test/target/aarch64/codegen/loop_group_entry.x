// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 group_walk(in const u64 *values, in const u64 *links,
                      in uptr steps, in uptr rounds) {
    u64 total = 0;
    uptr cursor = 0;
    for (uptr round = 0; round < rounds; ++round) {
        for (uptr step = 0; step < steps; ++step) {
            cursor = links[cursor] & 15;
            total += values[cursor] ^ step;
        }
        cursor = (cursor + round + 3) & 15;
    }
    return total ^ cursor;
}

[[noinline, runtime_only]]
static u64 reference_walk(in uptr steps, in uptr rounds) {
    u64 total = 0;
    uptr cursor = 0;
    for (uptr round = 0; round < rounds; ++round) {
        for (uptr step = 0; step < steps; ++step) {
            cursor = (cursor * 5 + 1) % 16;
            total += ((cursor * 4099) ^ 31) ^ step;
        }
        cursor = (cursor + round + 3) & 15;
    }
    return total ^ cursor;
}

global u32 test_main() {
    u64 values[16], links[16];
    for (uptr i = 0; i < 16; ++i) {
        values[i] = (i * 4099) ^ 31;
        links[i] = i * 5 + 1;
    }
    for (uptr steps = 0; steps < 17; ++steps) {
        for (uptr rounds = 0; rounds < 4; ++rounds) {
            if (group_walk(values, links, steps, rounds) != reference_walk(steps, rounds)) {
                return 1;
            }
        }
    }
    return 0;
}
