// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One helper called inside and outside a loop. Ordinary inlining expands
// the call in the loop within -finline-limit, and the call outside every
// loop only within -finline-growth-outside-loops, which still admits a
// helper no larger than its call. The helper is global, so that its body
// stays and called-once inlining leaves its other call alone, and its
// callers pass it no constant that would shrink it.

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

u32 doubled(in u32 value) { return value + value; }

global u32 scramble_once(in u32 value, in u32 salt) {
    return scramble(value, salt) + doubled(value);
}

[[always_inline]]
static u32 guarded(in u32 value, in u32 index) {
    if ((index & 31u32) == 0u32) return scramble(value, index);
    return value;
}

// This call of scramble is exposed by inlining and skips most iterations.
global u32 scramble_guarded(in u32 value, in u32 count) {
    for (u32 index = 0u32; index < count; index += 1u32)
        value = guarded(value, index);
    return value;
}

// Equal loop depths and growth. With a unit budget for just one
// splice, the two calls into the later loop break the tie.
global u32 scramble_rare(in u32 value, in u32 count) {
    u32 total = value;
    for (u32 index = 0u32; index < count; index += 1u32)
        total = scramble(total, index);
    return total ^ 1u32;
}

global u32 scramble_loop(in u32 value, in u32 count) {
    u32 total = value;
    for (u32 index = 0u32; index < count; index += 1u32)
        total = scramble(total, index);
    return total;
}

global u32 test_entry() {
    if (scramble_once($::runtime(5u32), $::runtime(7u32)) != 2202847822u32) return 1u32;
    if (scramble_once($::runtime(123456789u32), $::runtime(7u32)) != 1143253878u32) return 2u32;
    if (scramble_loop($::runtime(5u32), $::runtime(4u32)) != 377933336u32) return 3u32;
    if (scramble_loop($::runtime(99u32), $::runtime(9u32)) != 1947684414u32) return 4u32;
    if (scramble_rare($::runtime(5u32), $::runtime(4u32)) != 377933337u32) return 5u32;
    if (scramble_guarded($::runtime(5u32), $::runtime(4u32)) != 387815529u32) return 6u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
