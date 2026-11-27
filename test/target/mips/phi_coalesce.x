// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 accumulate_batches(in const u64 *data, in uptr count, in uptr times) {
    u64 total = 0;
    u64 round_bias = 0;
    for (uptr round = 0; round < times; ++round) {
        u64 sum = 0;
        for (uptr i = 0; i < count; ++i)
            sum += data[i];
        total += sum ^ round_bias;
        ++round_bias;
    }
    return total;
}

global i32 test_entry() {
    u64 data[5] = {0x100000001u64, 2u64, 3u64, 5u64, 8u64};
    if (accumulate_batches(data, 0, 3) != 3u64) return 1;
    if (accumulate_batches(data, 1, 3) != 0x300000004u64) return 2;
    if (accumulate_batches(data, 5, 3) != 0x300000036u64) return 3;
    if (accumulate_batches(data, 5, 0) != 0u64) return 4;
    return 0;
}
