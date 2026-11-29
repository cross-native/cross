// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 sw_step(in u64 x) { return x * 3u64 + 1u64; }

[[noinline]] global u64 sw_early(in u64 mode) {
    if (mode == 0u64) return 7u64;
    return sw_step(mode) + 3u64;
}

volatile u64 sw_inputs[4] = {3u64, 5u64, 9u64, 11u64};

[[noinline]] global u64 sw_select(in u64 mode) {
    const u64 common = sw_step(mode);
    if (mode == 0u64) return common + 7u64;
    const u64 a = sw_inputs[0];
    const u64 b = sw_inputs[1];
    const u64 c = sw_inputs[2];
    const u64 d = sw_inputs[3];
    return sw_step(mode + 1u64) + common + a * b + c * d;
}

[[noinline]] global u64 sw_loop(in u64 count) {
    u64 sum = sw_step(count);
    if (count == 0u64) return sum + 7u64;
    u64 item = sw_inputs[0];
    do {
        sum += sw_step(item);
        item += 2u64;
    } while (--count != 0u64);
    return sum;
}
