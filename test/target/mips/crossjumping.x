// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 tail_state = 0u32;

[[noinline, runtime_only, weak]]
global u32 tail_call(in u32 value) { return value * 5u32 + 1u32; }

[[noinline, runtime_only]]
global u32 shared_tail(in u32 select, in u32 value) {
    if (select != 0u32) {
        tail_state += value;
        u32 result = tail_call(value + 3u32);
        tail_state = result;
        return result * 7u32 + 11u32;
    } else {
        tail_state ^= value;
        u32 result = tail_call(value + 9u32);
        tail_state = result;
        return result * 7u32 + 11u32;
    }
}

[[noinline, runtime_only]]
global u32 shared_join(in u32 select, in u32 value) {
    u32 result = 0u32;
    if (select != 0u32) {
        tail_state += value;
        result = tail_call(value + 2u32);
        tail_state ^= result;
        result = result * 3u32 + 17u32;
    } else {
        tail_state -= value;
        result = tail_call(value + 6u32);
        tail_state ^= result;
        result = result * 3u32 + 17u32;
    }
    return result ^ tail_state;
}

[[noinline, runtime_only]]
global u64 shared_shift(in u32 amount, in i16 tag, in u32 value) {
    u64 word = (u64)value;
    if (tag != 0) word += 1u64;
    return word >> (amount & 63u32);
}

global u32 test_entry() {
    for (u32 v = 0u32; v < 40u32; ++v) {
        for (u32 s = 0u32; s < 2u32; ++s) {
            tail_state = 0u32;
            u32 expected = (v + (s != 0u32 ? 3u32 : 9u32)) * 5u32 + 1u32;
            if (shared_tail(s, v) != expected * 7u32 + 11u32) return 1u32;
            if (tail_state != expected) return 2u32;
            expected = (v + (s != 0u32 ? 2u32 : 6u32)) * 5u32 + 1u32;
            u32 state = (s != 0u32 ? tail_state + v : tail_state - v) ^ expected;
            if (shared_join(s, v) != ((expected * 3u32 + 17u32) ^ state)) return 3u32;
            if (tail_state != state) return 4u32;
        }
    }
    for (u32 shift = 0u32; shift < 66u32; ++shift) {
        u32 expected = (shift & 63u32) < 32u32 ? 18u32 >> (shift & 31u32) : 0u32;
        if (shared_shift(shift, -3i16, 17u32) != (u64)expected) return 5u32;
        expected = (shift & 63u32) < 32u32 ? 17u32 >> (shift & 31u32) : 0u32;
        if (shared_shift(shift, 0i16, 17u32) != (u64)expected) return 6u32;
    }
    return 0u32;
}
global u32 test_main() { return test_entry(); }
