// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct Pair { u64 value; u32 tag; };
u32 adjust(u32 x);
global u32 (*volatile back)(u32) = adjust;

[[section(FAST), noinline]] global u32 blend(struct Pair p, f64 scale) {
    u64 product = p.value * p.tag;
    u32 x = adjust((u32)(product >> 32));
    return x + back((u32)product) + (u32)(scale * (f64)p.tag);
}
