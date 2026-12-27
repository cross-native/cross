// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
global u32 selector = 5u32;
[[atomic]] global u32 counter;
global volatile u32 words[16];
const f64 factor;
u32 extra;
i32 pairs();
i32 loops();
i32 conversions();
i32 inverse_roots();

[[packed]] struct Readings { u8 tag; f32 single; f64 wide; };
global volatile struct Readings readings;

[[noinline]] global u32 choose(u32 i, u32 x) {
    switch (i) {
    case 0: return x - 3u32;
    case 1: return x * x;
    case 2: return x >> 1;
    case 3: return x ^ 97u32;
    case 4: return x | 8u32;
    case 5: return x * 7u32;
    case 6: return x & 51u32;
    case 7: return x << 3;
    case 8: return x + 89u32;
    case 9: return x / 5u32;
    case 10: return x + 10u32;
    case 11: return x + 11u32;
    case 12: return x + 12u32;
    case 13: return x + 13u32;
    default: return 0u32;
    }
}

[[noinline, section(".text.mem2")]] global f64 across(u32 i) {
    return (f64)choose(i, extra) * factor + 0.25;
}

global i32 run() {
    if (words[15] != 0u32) return 1;
    if ($::atomic_fetch_add(&counter, selector, $::memory::seq_cst) != 0u32) return 2;
    selector = selector + 1u32;
    if (across($::atomic_load(&counter, $::memory::acquire)) != 31.75) return 3;
    readings.tag = 7u8;
    readings.single = 1.5f32;
    readings.wide = -2.25;
    if ((f64)readings.single + readings.wide != -0.75 || readings.tag != 7u8) return 4;
    i32 result = pairs();
    if (result != 0) return result;
    result = loops();
    if (result != 0) return result;
    result = inverse_roots();
    if (result != 0) return result;
    return conversions();
}
