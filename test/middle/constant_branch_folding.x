// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Inlining leaves a choice of offsets. CCP decides the branch, then its
// single-input PHI exposes constants to the addition and conversion.
[[always_inline]] static i32 rounded(f32 value) {
    return (i32)(value + (value < 0.0f32 ? -0.5f32 : 0.5f32));
}
[[noinline]] global i32 folded_positive() { return rounded(12.25f32); }
[[noinline]] global i32 folded_negative() { return rounded(-12.25f32); }
[[noinline]] global i32 folded_chain() {
    return 3 * rounded(2.75f32) + rounded(-4.75f32);
}
[[noinline]] global i32 runtime_round(f32 value) { return rounded(value); }

global u32 test_entry() {
    if ($::runtime(folded_positive()) != 12 ||
        $::runtime(runtime_round(12.25f32)) != 12) return 1u32;
    if ($::runtime(folded_negative()) != -12 ||
        $::runtime(runtime_round(-12.25f32)) != -12) return 2u32;
    if ($::runtime(folded_chain()) != 4) return 3u32;
    if ($::runtime(runtime_round(0.5f32)) != 1 ||
        $::runtime(runtime_round(-0.5f32)) != -1) return 4u32;
    return 0u32;
}
global u32 test_main() { return test_entry(); }
