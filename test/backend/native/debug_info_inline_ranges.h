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
