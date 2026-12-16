// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 entries[16] = {11, 5, 2, 4, 7, 9, 10, 14, 1, 6, 0, 3, 15, 8, 13, 12};
static u32 bonus[16] = {19};

[[noinline]] global u32 rotate(u32 key, u32 n, u32 a, u32 b, u32 c, u32 d) {
    while (n--) {
        key = entries[key];
        a ^= bonus[key];
        a += key;
        b ^= key;
        c += a ^ b;
        d += key ^ c;
    }
    return d + c + b + a;
}

[[noinline]] global u32 inspect(u8 *p, uptr row, u32 start, u32 k, u32 n) {
    uptr line = (uptr)p + row;
    u32 result = *(u8 *)line;
    for (u32 j = 0; j < n; ++j) {
        result += p[row + k] ^ p[start + k];
        if (result > 500) break;
        k += 1;
    }
    return result + ((u8 *)line)[k];
}

[[abi("sysv_abi")]] global i32 check_indices() {
    u8 values[24] = {3, 17, 8, 2, 180, 55, 19, 4, 230, 167, 5, 113,
                     29, 47, 71, 89, 191, 247, 116, 37, 250, 0, 6, 83};
    if (rotate(3, 0, 17, 42, 5, 2) != 66) return 1;
    if (rotate(3, 40, 17, 42, 5, 2) != 108943) return 2;
    // The second subscript wraps to two on the first iteration.
    if (inspect(values, 7, 0xfffffffdu32, 5, 6) != 786) return 3;
    if (inspect(values, 7, 2, 1, 9) != 672) return 4;
    if (inspect(values, 1, 3, 2, 0) != 19) return 5;
    return 0;
}
