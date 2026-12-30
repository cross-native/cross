// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Words { u32 data[10]; };
global volatile u32 marker;
global void touch();

global u32 copy(u32 a, u32 b, struct Words *outp, struct Words *inp) {
    touch();
    marker = a + b;
    *outp = *inp;
    marker = 99;
    return outp->data[1];
}

global u32 put(u32 dead_value, u32 a, u32 b, u32 *p) {
    *p = dead_value;
    u32 part = (a & 0xffffff00) | (b & 255);
    p[1] = a;
    return part;
}
