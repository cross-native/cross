// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A memo whose values cross a call only when a lookup misses. The static
// estimate takes misses for rare, as sample_profile_cold.prof does, so lookup
// stores its volatile arguments around the call. When every lookup misses,
// the save costs tie and keeping the incoming registers avoids copies.
// The executable check in test_entry (test_main for AArch64) returns
// zero when the results match values computed independently.

global u32 fill_calls = 0u32;
global u32 memo_key = 0xffffffffu32;
global u32 memo_value = 0u32;

// Another definition may replace a weak one, so calls of fill change every
// register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 fill(in u32 key, in u32 salt) {
    fill_calls += 1u32;
    return key * 2246822519u32 + salt;
}

[[noinline, runtime_only]]
global u32 lookup(in u32 key, in u32 salt, in u32 weight) {
    if (memo_key != key) {
        memo_value = fill(key, salt);
        memo_key = key;
    }
    return memo_value * weight + key + salt;
}

global i32 test_entry() {
    u32 total = 0u32;
    for (u32 k = 0u32; k < 8u32; ++k) total += lookup(k, 3u32, k + 1u32);
    if (total != 0xe2bcdeb8u32 || fill_calls != 8u32) return 1;
    if (lookup(7u32, 3u32, 2u32) != 0x52e51292u32 || fill_calls != 8u32) return 2;
    if (one_way(11u32, 5u32, 9u32) != 0x40aa9c85u32 || fill_calls != 11u32) return 3;
    if (one_way(12u32, 5u32, 9u32) != 0x0000003cu32 || fill_calls != 11u32) return 4;
    if (choose_step(3u32) != 3u32 * 2246822519u32 + 6u32 ||
        choose_step(2u32) != 25u32) return 4;
    if (profiled_dispatch(0u32) != 11u32 ||
        profiled_dispatch(1u32) != 22u32 ||
        profiled_dispatch(2u32) != 33u32) return 5;
    for (u32 index = 0u32; index < 8u32; ++index) {
        if (profiled_choice(index) != 11u32 * (index + 1u32)) return 6;
    }
    if (profiled_latch(4u32, 0u32) != 2u32 * 2246822519u32) return 7;
    if (profiled_latch(0u32, 123u32) != 0u32 || fill_calls != 16u32) return 8;
    const u32 factor = 2246822519u32;
    const u32 expected = ((factor * factor + 1u32) * factor + 2u32) * factor + 3u32;
    if (profiled_inline_gap(1u32, 1u32) != expected ||
        profiled_inline_gap(1u32, 0u32) != 1u32 || fill_calls != 20u32) return 9;
    return 0;
}

global i32 test_main() { return test_entry(); }

// Values cross calls only where the low bits of `a` are 3. The static
// estimate saves the registers that they take on that path only;
// sample_profile_hot.prof, under which every run takes it, in the prologue.
[[noinline, runtime_only]]
global u32 one_way(in u32 a, in u32 b, in u32 c) {
    u32 total = a + b;
    if ((a & 7u32) == 3u32) {
        const u32 x = fill(a, b);
        const u32 y = fill(x ^ b, c);
        const u32 z = fill(y + c, a);
        total += x ^ y ^ z ^ b ^ c;
    }
    return total * 3u32 + c;
}

[[noinline, runtime_only]]
global u32 choose_step(in u32 value) {
    u32 result;
    if (value & 1u32) {
        result = fill(value, 3u32);
    } else {
        result = one_way(value, 4u32, 5u32);
    }
    return result + value;
}

global label destinations[3] = {
    profiled_dispatch::first, profiled_dispatch::second, profiled_dispatch::third
};

[[noinline, runtime_only]]
global u32 profiled_dispatch(in u32 index) {
    goto destinations[index];
first:
    return 11u32;
second:
    return 22u32;
third:
    return 33u32;
}

[[noinline, runtime_only]]
global u32 profiled_choice(in u32 selector) {
    u32 value = selector & 7u32;
    if (value == 0u32) return 11u32;
    if (value == 1u32) return 22u32;
    if (value == 2u32) return 33u32;
    if (value == 3u32) return 44u32;
    if (value == 4u32) return 55u32;
    if (value == 5u32) return 66u32;
    if (value == 6u32) return 77u32;
    return 88u32;
}

// The call and the skipped iteration join at an unsampled latch.
[[noinline, runtime_only]]
global u32 profiled_latch(in u32 length, in u32 exceptional) {
    u32 result = 0u32;
    for (u32 index = 0u32; index < length; ++index) {
        if (index & 1u32) continue;
        result = fill(index, result);
    }
    if (exceptional == 123u32) {
        result = fill(result, exceptional);
        result = fill(result ^ exceptional, length);
    }
    return result;
}

[[always_inline]]
global u32 repeated_fill(in u32 seed) {
    u32 result = seed;
    for (u32 index = 0u32; index < 4u32; ++index) {
        result = fill(result, index);
    }
    return result;
}

[[noinline, runtime_only]]
global u32 profiled_inline_gap(in u32 seed, in u32 mode) {
    u32 result = seed;
    if (mode != 0u32) {
        result ^= seed >> 1;
        result = repeated_fill(result);
    }
    if (mode == 123u32) {
        result = fill(result, mode);
        result = fill(result, mode + 1u32);
    }
    return result;
}
