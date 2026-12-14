// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 checkpoint;
global volatile u32 multiplier = 7;

[[always_inline]] static u32 leaf(in u32 value) {
    u32 adjusted = value * multiplier;
    checkpoint = adjusted;
    return adjusted + value;
}

[[always_inline]] static u32 outer(in u32 base) {
    u32 shifted = base + 3;
    return leaf(shifted);
}

global u32 entry(in u32 seed) {
    u32 first = outer(seed);
    // Keep the second base distinct from the inlined addition so
    // both calls have a concrete parameter location to inspect.
    return first + outer(seed ^ 10);
}

// Taking the address keeps the out-of-line definition beside the two copies.
global u32 (*volatile saved_leaf)(in u32) = &leaf;
