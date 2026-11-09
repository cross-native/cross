// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One helper called inside and outside a loop. Ordinary inlining expands
// the call in the loop within -finline-limit, and the call outside every
// loop only within -finline-growth-outside-loops, which still admits a
// helper no larger than its call. The helper is global, so that its body
// stays and called-once inlining leaves its other call alone.

global u32 scramble(in u32 value, in u32 salt) {
    u32 mixed = value ^ (salt * 2654435761u32);
    mixed ^= mixed >> 15u32;
    mixed *= 2246822519u32;
    mixed ^= mixed >> 13u32;
    if ((mixed & 1u32) != 0u32) mixed += salt;
    return mixed;
}

u32 doubled(in u32 value) { return value + value; }

global u32 scramble_once(in u32 value) {
    return scramble(value, 7u32) + doubled(value);
}

global u32 scramble_loop(in u32 value, in u32 count) {
    u32 total = value;
    for (u32 index = 0u32; index < count; index += 1u32)
        total = scramble(total, index);
    return total;
}

global u32 test_entry() {
    if (scramble_once($::runtime(5u32)) != 3256468914u32) return 1u32;
    if (scramble_once($::runtime(123456789u32)) != 2231466354u32) return 2u32;
    if (scramble_loop($::runtime(5u32), $::runtime(4u32)) != 835533598u32) return 3u32;
    if (scramble_loop($::runtime(99u32), $::runtime(9u32)) != 2273003904u32) return 4u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
