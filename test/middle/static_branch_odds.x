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

[[runtime_only, noinline]]
global u32 rare_clamps(in u32 key, in u32 value, in u32 seed) {
    if ($::expect(key < 201u32, 0)) seed = 7u32;
    else if ($::expect(key > 593u32, 0)) seed = 9u32;
    return (value << 5) ^ seed;
}

[[runtime_only, noinline]]
global u32 scan_until(in u32 *ptr, in u32 limit, in u32 seed) {
    while (*ptr < limit) {
        ptr += 1;
        seed += 5u32;
    }
    return *ptr ^ seed;
}

[[runtime_only, noinline]]
global i32 short_join(in i32 k, in i32 limit, in i32 *input, in i32 *dest) {
    i32 amount;
    if (k < 12) {
        amount = 93;
    } else {
        i32 original = *input ^ k;
        if (original < limit) amount = original;
        else amount = 93;
    }
    *dest = amount;
    return amount ^ k;
}

global volatile u32 pair_first;
global volatile u32 pair_second;

[[runtime_only, noinline]]
global u32 checked_pair(in u32 *gate, in u32 *value) {
    if (*gate != 309u32) {
        pair_first = value[0];
        pair_second = value[1];
    }
    return branch_marker;
}

[[runtime_only, noinline]]
global void conditional_output(in u32 *flag, in u32 *items, in u32 *dest) {
    if (*flag != 309u32) {
        for (u32 i = 0u32; i < 17u32; ++i) {
            u32 value = items[i];
            if (value != 0u32) {
                *dest = value ^ i;
                dest += 1;
            }
        }
    }
    return;
}

global u32 join_lookup[8];

[[runtime_only, noinline]]
global u32 *guarded_destination(in i32 key, in i32 limit, in i32 *source, in i32 *dest) {
    i32 value;
    if (key < 12) {
        value = 93;
    } else {
        i32 candidate = *source ^ key;
        if (candidate < limit) value = candidate;
        else value = 93;
    }
    u32 *table = &join_lookup[0];
    *dest = value;
    return table + (value & 7);
}

[[runtime_only, noinline]]
global u32 join_paths(in u32 side, in u32 lane, in u32 input) {
    u32 value;
    if (side < lane) {
        value = input + 3u32;
    } else {
        if (input < lane) {
            branch_marker = 17u32;
            value = input + lane;
        } else {
            branch_marker = 19u32;
            value = lane - input;
        }
        value ^= branch_marker;
    }
    return (value + branch_marker) * 3u32;
}

[[runtime_only, noinline]]
global void sampled_store(in u32 *gate, in u32 *dest, in u32 sample) {
    dest[1] = *gate;
    if ((*gate & 8u32) != 0u32) *dest = sample;
    dest[2] = sample;
}

[[runtime_only, noinline]]
global void masked_store(in u32 *words, in u32 mask) {
    if ((words[0] & mask) != 0u32) words[1] = mask;
}

[[runtime_only, noinline]]
global void masked_update(in u32 *words, in u32 mask) {
    if ((words[0] & mask) != 0u32) words[1] += 3u32;
}

[[runtime_only, noinline]]
global void store_with_common_value(in u32 *gate, in u32 *dest, in u32 sample) {
    u32 value = sample ^ 31u32;
    if ((*gate & 8u32) != 0u32) *dest = sample;
    dest[1] = value;
}

[[runtime_only, noinline]]
global u32 update_limit(in u32 value, in u32 *limit, in u32 *other) {
    if (*limit < value) *limit = value;
    return *other ^ value;
}

[[runtime_only, noinline]]
global f32 recorded_high(in f32 value, in f32 high, in f32 *dest) {
    if (value > high) {
        *dest = high;
        high = value;
    }
    return high * 1.5f32 + value;
}

global u32 join_total;
global u32 join_maximum;

[[runtime_only, noinline]]
global u32 sample_total(in u32 x) {
    return x ^ join_total;
}

[[runtime_only, noinline]]
global u32 record_peak(in u32 x) {
    u32 sample = sample_total(x);
    join_total += sample;
    if (join_total > join_maximum) join_maximum = join_total;
    return sample;
}

[[runtime_only, noinline]]
global u32 record_peak_at(in u32 x, in u32 *peak) {
    u32 sample = sample_total(x);
    join_total += sample;
    if (join_total > *peak) *peak = join_total;
    return sample;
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
    if (rare_clamps(250u32, 2u32, 13u32) != 77u32) return 22;
    if (rare_clamps(200u32, 2u32, 13u32) != 71u32) return 23;
    if (rare_clamps(600u32, 2u32, 13u32) != 73u32) return 24;
    u32 items[4] = {2u32, 5u32, 8u32, 11u32};
    if (scan_until(&items[0], 1u32, 4u32) != 6u32) return 25;
    if (scan_until(&items[0], 8u32, 4u32) != 6u32) return 26;
    if (scan_until(&items[0], 11u32, 4u32) != 24u32) return 27;
    i32 source = 34;
    i32 result = 0;
    if (short_join(15, 50, &source, &result) != 34 || result != 45) return 28;
    if (short_join(7, 50, &source, &result) != 90 || result != 93) return 29;
    if (short_join(15, 10, &source, &result) != 82 || result != 93) return 30;
    branch_marker = 64u32;
    if (checked_pair(&flag, &items[0]) != 64u32 ||
        pair_first != 2u32 || pair_second != 5u32) return 31;
    flag = 309u32;
    if (checked_pair(&flag, &items[2]) != 64u32 ||
        pair_first != 2u32 || pair_second != 5u32) return 32;
    u32 inputs[17] = {7u32, 0u32, 10u32};
    u32 outputs[3] = {1u32, 2u32, 3u32};
    conditional_output(&flag, &inputs[0], &outputs[0]);
    if (outputs[0] != 1u32 || outputs[1] != 2u32) return 33;
    flag = 0u32;
    conditional_output(&flag, &inputs[0], &outputs[0]);
    if (outputs[0] != 7u32 || outputs[1] != 8u32 || outputs[2] != 3u32) return 34;
    if (guarded_destination(15, 50, &source, &result) != &join_lookup[5] || result != 45) return 35;
    if (guarded_destination(7, 50, &source, &result) != &join_lookup[5] || result != 93) return 36;
    if (guarded_destination(15, 10, &source, &result) != &join_lookup[5] || result != 93) return 37;
    branch_marker = 11u32;
    if (join_paths(1u32, 4u32, 2u32) != 48u32 || branch_marker != 11u32) return 38;
    if (join_paths(6u32, 4u32, 2u32) != 120u32 || branch_marker != 17u32) return 39;
    if (join_paths(6u32, 3u32, 3u32) != 114u32 || branch_marker != 19u32) return 40;
    flag = 0u32;
    sampled_store(&flag, &outputs[0], 12u32);
    if (outputs[0] != 7u32 || outputs[1] != 0u32 || outputs[2] != 12u32) return 41;
    sampled_store(&outputs[2], &outputs[0], 8u32);
    if (outputs[0] != 8u32 || outputs[1] != 12u32 || outputs[2] != 8u32) return 42;
    masked_store(&outputs[0], 1u32);
    masked_update(&outputs[0], 1u32);
    if (outputs[1] != 12u32) return 43;
    masked_store(&outputs[0], 8u32);
    masked_update(&outputs[0], 8u32);
    if (outputs[1] != 11u32) return 44;
    store_with_common_value(&flag, &outputs[0], 2u32);
    if (outputs[0] != 8u32 || outputs[1] != 29u32) return 45;
    store_with_common_value(&outputs[2], &outputs[0], 7u32);
    if (outputs[0] != 7u32 || outputs[1] != 24u32) return 46;
    u32 limit = 5u32;
    if (update_limit(3u32, &limit, &outputs[0]) != 4u32 || limit != 5u32) return 47;
    if (update_limit(12u32, &limit, &limit) != 0u32 || limit != 12u32) return 48;
    f32 old = 1.0f32;
    if (recorded_high(2.0f32, 4.0f32, &old) != 8.0f32 || old != 1.0f32) return 49;
    if (recorded_high(6.0f32, 2.0f32, &old) != 15.0f32 || old != 2.0f32) return 50;
    join_total = 2u32;
    join_maximum = 4u32;
    if (record_peak(1u32) != 3u32 || join_maximum != 5u32) return 51;
    if (record_peak(5u32) != 0u32 || join_total != 5u32) return 52;
    if (record_peak_at(4u32, &join_total) != 1u32 || join_total != 6u32) return 53;
    if (record_peak_at(1u32, &join_maximum) != 7u32 || join_maximum != 13u32) return 54;
    return 0;
}

global i32 test_main() { return test_entry(); }
