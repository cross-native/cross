// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 gate;
global volatile f32 observed;

[[noinline]] global u32 bound(in u32 n) { return n; }

[[noinline]] global f32 pair_live(in f32 x) {
    if ($::expect(bound(gate) == 1u32, 1)) return 13.0f32;
    register volatile f32 even "f20" = x;
    for (u32 i = 0u32; i < bound(1u32); ++i) observed = even;
    for (u32 i = 0u32; i < bound(3u32); ++i) {
        if (gate == 2u32) return 2.0f32;
    }
    // The save slot holds both halves. Writing the odd register must keep
    // the even value live across the intervening integer loop.
    for (u32 i = 0u32; i < bound(1u32); ++i) {
        register volatile f32 odd "f21" = 3.0f32;
        observed = even + odd;
    }
    return observed;
}

global u32 test_entry() {
    return $::runtime(pair_live(7.0f32)) == 10.0f32 ? 0u32 : 57u32;
}
