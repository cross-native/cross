// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The second subscript reuses the first one's wide index across the
// switch. The narrow selector dies at the dispatch.
[[noinline]] global u32 update(u32 n, u32 *p, u8 *table) {
    if (!table[n]) *p += 7;
    switch (n) {
    case 0: p[0] += 1; break;
    case 1: p[1] += 3; break;
    case 2: p[2] += 7; break;
    case 3: p[0] *= 3; break;
    case 4: p[1] *= 8; break;
    case 5: p[2] += 6; break;
    case 6: p[0] += 5; break;
    case 7: p[1] *= 6; break;
    case 8: p[2] *= 5; break;
    case 9: p[0] *= 9; break;
    }
    return table[n];
}

global i32 test_entry() {
    u8 table[11] = {0,1,2,3,4,5,6,7,8,9,10};
    u32 values[3] = {0,0,0};
    for (u32 n = 0; n < 11; ++n) {
        if (update(n, values, table) != n) return 1;
    }
    return values[0] != 261 || values[1] != 144 || values[2] != 65;
}
