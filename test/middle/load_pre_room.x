// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void ring();

// The local bound can alias the store. Its address never reaches ring,
// so retaining it past ring competes for preserved registers.
global u32 meter(i32 n, i32 alias, i32 *other, u32 *p, u32 *salt) {
    i32 limit = n;
    i32 *dst = alias ? &limit : other;
    u32 a = salt[0], b = salt[1], c = salt[2], d = salt[3], e = salt[4], f = salt[5], g = salt[6];
    u32 total = 0;
    for (i32 k = 0; k < limit; k++) {
        u32 x = p[k];
        if (x == 5)
            *dst = k + 2;
        if (x == 7)
            ring();
        total += ((a + x) ^ b) + ((c + x) ^ d) + ((e + x) ^ f) + g;
    }
    return total;
}
