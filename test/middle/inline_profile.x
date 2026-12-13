// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Inlining guided by inline_profile.prof (-fprofile-sample-use). Without
// the profile, the calls of scramble outside loops grow their callers more
// than -finline-growth-outside-loops admits at -O2, widen does not fit
// -finline-limit, and calls in loops of scramble inline. The profile shows
// the calls in hot_once, widen_loop, and twice's inlined relay hot, the
// one in warm_once rare (its line runs often, but its call targets give
// scramble few calls), and the call of scramble in rare_loop never run; it
// inlined relay into twice when it was profiled, but not reach into
// reached (defined first, so that it inlines reach before reach inlines
// scramble), so the call that reach makes counts by reach's own record.
// Hot calls inline, the rare call stays when it grows the caller, the never-run
// call stays, and pick, no larger than its call, inlines anyway. bits_once
// inlines count_bits, whose loop then counts by count_bits's own record and
// stays out of a cold part. The profile inlined scramble into kept_call,
// whose line of the call has no count of its own: where the call stays,
// its block counts the inlined call's entries and stays out of a cold part
// too, although the else branch accounts for all of the condition's runs.

global u32 scramble(in u32 value, in u32 salt) {
    u32 mixed = value ^ (salt * 2654435761u32);
    mixed ^= mixed >> 15u32;
    mixed *= 2246822519u32;
    mixed ^= mixed >> 13u32;
    mixed *= 3266489917u32;
    mixed ^= mixed >> 16u32;
    if ((mixed & 1u32) != 0u32) mixed += salt;
    return mixed;
}

global u32 pick(in u32 value, in u32 salt) { return value ^ salt; }

global u32 hot_once(in u32 value, in u32 salt) {
    return scramble(value, salt) + 1u32;
}

global u32 warm_once(in u32 value, in u32 salt) {
    return scramble(value, salt) + 2u32;
}

global u32 rare_loop(in u32 value, in u32 count) {
    u32 total = value;
    for (u32 index = 0u32; index < count; index += 1u32) {
        if (total == 0u32)
            total = scramble(total, index) ^ pick(index, 9u32);
        else
            total = pick(total, index) + 3u32;
    }
    return total;
}

global u32 widen(in u32 value, in u32 salt) {
    u32 mixed = value ^ (salt * 2246822519u32);
    mixed ^= mixed >> 16u32;
    mixed *= 2654435761u32;
    mixed ^= mixed >> 13u32;
    mixed *= 3266489917u32;
    mixed ^= mixed >> 15u32;
    if ((mixed & 2u32) != 0u32) mixed ^= salt * 668265263u32;
    mixed ^= mixed >> 11u32;
    mixed *= 374761393u32;
    mixed ^= mixed >> 17u32;
    mixed *= 2246822519u32;
    if ((mixed & 4u32) != 0u32) mixed += salt ^ 0x9e3779b9u32;
    mixed ^= mixed >> 7u32;
    mixed *= 3266489917u32;
    mixed ^= mixed >> 12u32;
    if ((mixed & 8u32) != 0u32) mixed -= salt * 3u32;
    mixed ^= mixed >> 9u32;
    mixed *= 668265263u32;
    mixed ^= mixed >> 14u32;
    mixed *= 2654435761u32;
    return mixed ^ (mixed >> 10u32);
}

global u32 widen_loop(in u32 value, in u32 count) {
    u32 total = value;
    for (u32 index = 0u32; index < count; index += 1u32)
        total = widen(total, index);
    return total;
}

global u32 relay(in u32 value) {
    return scramble(value, 11u32) ^ value;
}

global u32 twice(in u32 value) {
    return relay(value) + relay(value + 1u32);
}

global u32 reached(in u32 value) {
    return reach(value) + 5u32;
}

global u32 reach(in u32 value) {
    return scramble(value, 13u32) - value;
}

global u32 count_bits(in u32 value) {
    u32 count = 0u32;
    u32 rest = value;
    while (rest != 0u32) {
        rest &= rest - 1u32;
        count += 1u32;
    }
    return count;
}

global u32 bits_once(in u32 value, in u32 salt) {
    return count_bits(value ^ salt) * 3u32;
}

global u32 kept_call(in u32 value, in u32 salt) {
    u32 result = value + salt;
    if (value != 0u32)
        result = scramble(value, salt);
    else
        result = result * 3u32;
    return result;
}

[[link_name("mix_word")]]
static u32 mix_word(in u32 value) {
    value ^= value >> 5u32;
    value *= 7u32;
    return value ^ (value >> 3u32);
}

global u32 cold_once(in u32 value) {
    return mix_word(value) + 1u32;
}

[[always_inline]] global u32 accumulate(in volatile u32 *it, in u32 size) {
    u32 result = 0;
    do {
        result += *it++;
        result ^= 1u32;
    } while (--size != 0u32);
    return result;
}

[[noinline]] global u32 walk_buffer(in volatile u32 *it, in u32 size) {
    u32 total = 17;
    if (size != 0u32) {
        total = accumulate(it, size);
    }
    return total;
}

global u32 test_entry() {
    u32 items[3] = { 2, 4, 8 };
    if (walk_buffer(items, $::runtime(3u32)) != 15u32) return 12u32;
    if (walk_buffer(items, $::runtime(0u32)) != 17u32) return 13u32;
    if (hot_once($::runtime(5u32), $::runtime(7u32)) != 2202847813u32) return 1u32;
    if (warm_once($::runtime(5u32), $::runtime(7u32)) != 2202847814u32) return 2u32;
    if (rare_loop($::runtime(5u32), $::runtime(6u32)) != 20u32) return 3u32;
    if (rare_loop($::runtime(0u32), $::runtime(3u32)) != 12u32) return 4u32;
    if (widen_loop($::runtime(5u32), $::runtime(3u32)) != 1919071194u32) return 5u32;
    if (twice($::runtime(99u32)) != 2166383263u32) return 6u32;
    if (reached($::runtime(99u32)) != 2173529954u32) return 7u32;
    if (bits_once($::runtime(0xf0f0u32), $::runtime(0x0ff0u32)) != 24u32) return 8u32;
    if (kept_call($::runtime(5u32), $::runtime(7u32)) != 2202847812u32) return 9u32;
    if (kept_call($::runtime(0u32), $::runtime(7u32)) != 21u32) return 10u32;
    if (cold_once($::runtime(7u32)) != 56u32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
