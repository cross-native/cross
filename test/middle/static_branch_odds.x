// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 branch_marker;

[[runtime_only, noinline]]
global void record_branch(in u32 value) {
    branch_marker = value;
}

[[runtime_only, noinline]]
global u32 call_check(in u32 left, in u32 right) {
    if (left < right) record_branch(41u32);
    return left ^ right;
}

[[runtime_only, noinline]]
global u32 store_check(in u32 left, in u32 right) {
    if (left < right) branch_marker = 51u32;
    return left ^ right;
}

[[runtime_only, noinline]]
global u32 zero_check(in u32 value) {
    if ((value & 60u32) == 0u32) branch_marker = 61u32;
    else branch_marker = 63u32;
    return branch_marker;
}

[[runtime_only, noinline]]
global u32 hinted_check(in u32 value) {
    if ($::expect((value & 60u32) == 0u32, 1)) {
        branch_marker = 71u32;
    } else {
        branch_marker = 73u32;
    }
    return branch_marker;
}

[[runtime_only, noinline]]
global u32 rotated_check(in u32 size) {
    u32 value = 0u32;
    for (u32 i = 0u32; i < size; ++i) {
        value += i * 3u32;
        if ((i & 15u32) == 0u32) branch_marker = i;
        value ^= i + 1u32;
    }
    return value;
}

[[runtime_only, noinline]]
global u32 conditional_step(in u32 count, in u32 value) {
    if (value < 17u32) count += 1u32;
    return count;
}

[[runtime_only, noinline]]
global u32 conditional_down(in u32 count, in u32 value) {
    if (value >= 17u32) count -= 1u32;
    return count;
}

[[runtime_only, noinline]]
global u32 shared_delay(in u32 key, in u32 value, in u32 sum, in u32 *target) {
    if ($::expect(key == 0u32, 0)) *target = value;
    return (sum << 5) ^ value;
}

[[runtime_only, noinline]]
global u32 slot_path(in u32 *condition, in u32 *target, in u32 value) {
    if ($::expect(*condition != 0u32, 0)) *target = value + 7u32;
    return *target ^ value;
}

[[runtime_only, noinline]]
global u32 slot_read(in u32 *restrict source, in u32 key, in u32 *restrict target) {
    if ($::expect(key != 0u32, 1)) {
        u32 value = *source;
        *target = key;
        return value + key;
    }
    return key;
}

global i32 test_entry() {
    u32 item = 5u32;
    u32 flag = 0u32;
    if (call_check(2u32, 4u32) != 6u32 || branch_marker != 41u32) return 6;
    if (call_check(4u32, 2u32) != 6u32 || branch_marker != 41u32) return 7;
    if (store_check(2u32, 4u32) != 6u32 || branch_marker != 51u32) return 8;
    if (store_check(4u32, 2u32) != 6u32 || branch_marker != 51u32) return 9;
    if (zero_check(0u32) != 61u32 || zero_check(4u32) != 63u32) return 10;
    if (hinted_check(0u32) != 71u32 || hinted_check(4u32) != 73u32) return 11;
    if (rotated_check(0u32) != 0u32 || rotated_check(4u32) != 28u32 || branch_marker != 0u32) return 13;
    if (conditional_step(0xffffffffu32, 16u32) != 0u32 || conditional_step(7u32, 17u32) != 7u32) return 14;
    if (conditional_down(0u32, 17u32) != 0xffffffffu32 || conditional_down(8u32, 16u32) != 8u32) return 15;
    if (shared_delay(1u32, 7u32, 2u32, &item) != 71u32 || item != 5u32) return 16;
    if (shared_delay(0u32, 7u32, 2u32, &item) != 71u32 || item != 7u32) return 17;
    if (slot_path(&flag, &item, 2u32) != 5u32 || item != 7u32) return 18;
    flag = 1u32;
    if (slot_path(&flag, &item, 2u32) != 11u32 || item != 9u32) return 19;
    if (slot_read(&item, 0u32, &flag) != 0u32 || flag != 1u32) return 20;
    if (slot_read(&item, 5u32, &flag) != 14u32 || flag != 5u32) return 21;
    return 0;
}

global i32 test_main() { return test_entry(); }
