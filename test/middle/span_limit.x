// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sheet { i32 count; u32 *marks; };
global void emit_coupon(struct Sheet *s, i32 k, u32 h);

global u32 decode_sheet(struct Sheet *s, u32 *salt) {
    u32 a = salt[0], b = salt[1], c = salt[2], d = salt[3];
    u32 e = salt[4], f = salt[5], g = salt[6];
    u32 debt = 0;
    for (i32 k = 0; k < s->count; k++) {
        u32 h = s->marks[k];
        if (h & 128) emit_coupon(s, k, ((h + a) ^ b) + ((c ^ d) & e) + (f ^ g));
        debt += h;
    }
    return debt;
}
