// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[always_inline]] static u32 portion(u32 value) {
    u32 mixed = value ^ (value >> 3);
    return mixed / 10u32;
}

[[always_inline]] static u32 quantize(u32 value) {
    u32 scaled = portion(value + 123u32);
    return scaled ^ (value << 4);
}

// Both arms advance the cursor equally. Promotion creates a phi at
// the join and the optimizer builds the common address there.
[[always_inline]] static u32 *advance(u32 *p, u32 flag, u32 x) {
    if (flag) {
        *p++ = x;
        *p++ = x + 1;
    } else {
        *p++ = x + 2;
        *p++ = x + 3;
    }
    *p++ = 7;
    return p;
}

[[always_inline]] static u32 *append(u32 *p, u32 flag, u32 x) {
    return advance(p, flag, x + 17);
}
