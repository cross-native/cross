// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 stir(in u32 x) { return x * 3u32 + 1u32; }

[[noinline]] global u32 adjusted(in u32 x) { return stir(x) + 7u32; }

[[noinline]] global void write_result(in u32 *p, in u32 x) {
    *p = stir(x) + 5u32;
}

[[noinline]] global u32 early_exit(in u32 x) {
    if (x == 0u32) return 3u32;
    return stir(x) + 2u32;
}

[[noinline]] global u32 several_exits(in u32 x) {
    const u32 y = stir(x);
    if (x < 4u32) return y + 11u32;
    if (x < 9u32) return y ^ 37u32;
    return y - 2u32;
}

[[noinline]] global u32 kept_values(in u32 a, in u32 b, in u32 c) {
    return stir(a) + a + b + c;
}

[[noinline]] global void prepare_pair(in u32 *values, in u32 x) {
    values[0] = stir(x);
    values[1] = x ^ 37u32;
}

[[noinline]] global u32 local_sum(in u32 x) {
    u32 values[2];
    prepare_pair(&values[0], x);
    return values[0] + values[1];
}

[[noinline]] global u32 branch_suffix(in u32 x, in u32 y) {
    u32 v = stir(x);
    if (y != 0u32) v = v * 5u32 ^ y;
    return ((v + 1u32) * 9u32 ^ x) + 5u32;
}

global u32 saved_even = 0u32;
global u32 saved_odd = 0u32;

[[noinline]] global void choose_store(in u32 x) {
    if ((x & 1u32) == 0u32) saved_even = stir(x);
    else saved_odd = stir(x + 9u32);
}

global volatile u32 join_left = 0u32;
global volatile u32 join_right = 0u32;

[[noinline]] static u32 join_input(in u32 x) { return x + 11u32; }

[[noinline]] global u32 joined_value(in u32 x, in u32 mode) {
    u32 value = join_input(x);
    if (mode == 1u32) {
        join_left = x + 7u32;
        value += join_left;
    } else if (mode == 2u32) {
        join_right = x ^ 11u32;
        value -= join_right;
    } else {
        value ^= x;
        join_left = value;
    }
    return value;
}

[[noinline]] global void joined_store(in u32 *p, in u32 x, in u32 mode) {
    u32 value = join_input(x);
    if (mode == 1u32) {
        join_left = value;
        value += x;
    } else {
        join_right = value;
        value -= x;
    }
    *p = value;
}

global u32 test_entry() {
    if (joined_value(5u32, 1u32) != 28u32 || join_left != 12u32) return 10u32;
    if (joined_value(5u32, 2u32) != 2u32 || join_right != 14u32) return 11u32;
    if (joined_value(5u32, 0u32) != 21u32 || join_left != 21u32) return 12u32;
    u32 joined = 0u32;
    joined_store(&joined, 5u32, 1u32);
    if (joined != 21u32 || join_left != 16u32) return 13u32;
    joined_store(&joined, 5u32, 2u32);
    if (joined != 11u32 || join_right != 16u32) return 14u32;
    u32 v = 0u32;
    for (u32 i = 0u32; i < 25u32; ++i) {
        if (adjusted(i) != i * 3u32 + 8u32) return 1u32;
        write_result(&v, i);
        if (v != i * 3u32 + 6u32) return 2u32;
        if (early_exit(i) != (i == 0u32 ? 3u32 : i * 3u32 + 3u32)) return 3u32;
        const u32 y = i * 3u32 + 1u32;
        const u32 which = i % 5u32;
        const u32 v = which != 0u32 ? y * 5u32 ^ which : y;
        if (branch_suffix(i, which) != (((v + 1u32) * 9u32 ^ i) + 5u32)) return 7u32;
        if (local_sum(i) != y + (i ^ 37u32)) return 6u32;
        if (several_exits(i) != (i < 4u32 ? y + 11u32 :
                                 i < 9u32 ? y ^ 37u32 : y - 2u32)) return 4u32;
        choose_store(i);
        if ((i & 1u32) == 0u32) {
            if (saved_even != y) return 8u32;
        } else if (saved_odd != y + 27u32) return 9u32;
        if (kept_values(i, 19u32, 101u32) != i * 4u32 + 121u32) return 5u32;
    }
    return 0u32;
}
