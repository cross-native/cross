// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 observed = 0u32;

[[noinline, runtime_only]]
global void mark(in u32 key) {
    observed = observed + key;
}

[[noinline, runtime_only]]
global void mark_empty() {
    observed = observed + 8u32;
}

[[noinline, runtime_only]]
global u32 mix(in u32 seed) {
    return seed ^ 59u32;
}

[[noinline]]
global u32 frame_branch(in u32 key, in u32 *values) {
    if (key != 0u32) {
        mark(key);
        return values[0];
    }
    mark_empty();
    return 5u32;
}

[[noinline]]
global u32 frame_return(in u32 *values) {
    values[2] = mix(values[1]);
    return values[0];
}

[[noinline, runtime_only]]
global void mark_value(in u32 *values) {
    observed = observed + values[1];
}

[[noinline, runtime_only]]
global u32 frame_guard(in u32 *values) {
    if (values[2] == 0u32) return 6u32;
    mark_value(values);
    return 9u32;
}

global u32 test_entry() {
    u32 values[3] = {11u32, 7u32, 0u32};
    if (frame_branch(7u32, &values[0]) != 11u32) return 1u32;
    if (frame_branch(0u32, &values[0]) != 5u32) return 2u32;
    if (frame_guard(&values[0]) != 6u32) return 3u32;
    if (frame_return(&values[0]) != 11u32 || values[2] != 60u32) return 4u32;
    if (frame_guard(&values[0]) != 9u32) return 5u32;
    return observed == 22u32 ? 0u32 : 6u32;
}
