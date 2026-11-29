// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("callee-home"), noinline, variadic(u64 *cursor "next")]]
global u64 collect(in u64 seed, ...) {
    return seed + cursor[0] * 2u64 + cursor[1] * 3u64 + cursor[2] * 5u64;
}

[[abi("callee-home"), noinline, variadic(u64 *cursor "next")]]
global u64 exhausted(in u64 seed, in u64 second, in u64 third, ...) {
    return seed + second + third + cursor[0];
}

[[abi("callee-state"), noinline, variadic(u64 *below "below")]]
global u64 separate(in u64 seed, ...) {
    volatile u64 *state = below;
    *state = seed + 1u64;
    return *state;
}

global u32 variadic_home_entry() {
    if (collect(7u64, 2u64, 3u64, 4u64) != 40u64) return 1u32;
    if (exhausted(1u64, 2u64, 3u64, 4u64) != 10u64) return 2u32;
    if (separate(300u64) != 301u64) return 3u32;
    return 0u32;
}
