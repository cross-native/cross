// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Exercise the scalar subset shared with GNU as and the MIPS ELF linkers.
global u32 checksum(in u32 *p, in u32 count, in u32 seed) {
    while (count) {
        seed = (seed << 5 | seed >> 27) ^ *p;
        p++;
        count--;
    }
    return seed;
}
