// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Only the high bits reach the return. The old low word is no longer
// available after the XOR is bypassed, even under a dependent name.
[[noinline]] global u32 high_part(in u32 left, in u32 right) {
    u64 combined = ((u64)left << 32) | (u64)(right ^ 0x9e3779b9u32);
    u32 increment = left + 1u32;
    return (u32)(combined >> 40) ^ increment;
}

[[noinline]] global u32 upper(in u32 left, in u32 right) {
    u32 joined = (left << 16) | (right ^ 0x735u32);
    u32 derived = joined ^ (left << 20);
    u32 high = derived >> 16;
    return high + right;
}

// A register copy into the ABI result may take no space. The last
// assignment is still in the return register at the return itself.
[[noinline]] global u32 finish(in u32 a, in u32 b, in u32 limit) {
    u32 total = b;
    u32 state = a;
    u32 steps = 0;
    while (steps <= limit) {
        state = state * 1664525u32 + 1013904223u32;
        steps += 1;
        if (state & 1u32)
            total = total * 3u32 + state;
        else
            total = total ^ (state >> 3);
    }
    total += 116;
    return total;
}

// The first comparison alone does not determine the loop condition.
[[noinline]] global u32 test_again(in u32 a, in u32 b, in u32 limit) {
    u32 sum = b;
    u32 state = a * 2654435761u32 + 66u32;
    u32 steps = 0;
    bool again = 1 == 1;
    while (again) {
        state = state * 1664525u32 + 1013904223u32;
        u32 value = (state >> 13) & 255u32;
        sum = sum * 3u32 + value;
        steps += 1;
        again = value >= 175u32;
        if (!again)
            again = (value & 3u32) <= 3u32;
        if (steps > limit)
            again = 1 == 0;
    }
    sum ^= steps;
    return sum + 171u32;
}

// Rotation leaves the initial value available independently of the result.
[[noinline]] global u64 carried(in u64 start, in u64 scale, in u64 extra) {
    u64 running = start;
    for (u32 i = 0; i < 5; ++i)
        running = scale / (running | 1u64);
    u64 other = start ^ (extra < scale ? extra : 0u64 - extra);
    return running + other;
}

// The partial product can occupy the accumulator's register between
// the subtract and the add, including on a duplicated backedge.
[[noinline]] global u32 accumulate(in u32 a, in u32 b, in u32 limit) {
    u32 amount = b;
    u32 state = a * 2654435761u32 + 37u32;
    u32 steps = 0u32;
    bool more = 1u32 == 1u32;
    while (more) {
        if (steps > limit)
            break;
        state = state * 1664525u32 + 1013904223u32;
        u32 v = (state >> 13u32) & 255u32;
        amount = amount * 3u32 + v;
        steps = steps + 1u32;
        more = v < 85u32 && amount >= 138u32;
    }
    amount = amount ^ steps;
    amount = amount + 165u32;
    return amount;
}

[[noinline]] global u32 low_word(in const u64 *ptr, in u32 addend) {
    u64 whole = *ptr;
    u32 part = (u32)whole;
    return part ^ addend;
}

[[noinline, runtime_only]] global u32 outside(in u32 n) { return n * 7u32 + 1u32; }

// The frame is built on the path that calls. In front of that block is
// one in which `mask` still has the register that `kept` has taken.
[[noinline]] global u32 framed(in u32 a, in u32 mask, in u32 c) {
    u32 half;
    if (a & 1u32)
        half = (mask << (c & 7u32)) ^ (a >> 3);
    else
        half = (mask >> (c & 15u32)) + (a >> 5);
    u32 kept = (mask & c) ^ (mask >> 3);
    if (half == kept)
        kept = outside(half) + kept;
    return half ^ kept;
}
