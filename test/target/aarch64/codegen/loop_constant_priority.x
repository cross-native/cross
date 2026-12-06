// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 loop_priority(in const u32 *words, in uptr count, in u32 seed,
                         in volatile u32 *events) {
    u32 hash = seed;
    for (uptr index = 0; index < count; ++index) {
        u32 word = words[index];
        if ($::expect((word & 64u32) != 0u32, 0)) {
            events[0] = 131u32;
            if ((word & 128u32) != 0u32) {
                events[1] = 137u32;
                events[2] = 139u32;
            } else {
                events[2] = 149u32;
            }
        }
        hash = hash * 31u32 + word * 7u32;
    }
    return hash;
}

global u32 test_main() {
    u32 words[4] = {3u32, 65u32, 195u32, 7u32};
    volatile u32 events[3] = {0u32, 0u32, 0u32};
    if (loop_priority(words, 0, 17u32, events) != 17u32 || events[0] != 0u32) return 1u32;
    if (loop_priority(words, 2, 17u32, events) != 17443u32 ||
        events[0] != 131u32 || events[1] != 0u32 || events[2] != 149u32) return 2u32;
    if (loop_priority(words, 4, 17u32, events) != 16805087u32 ||
        events[0] != 131u32 || events[1] != 137u32 || events[2] != 139u32) return 3u32;
    return 0u32;
}
