// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 combine(u32 a, u32 b) { return a * 23 + (b ^ 13); }
[[noinline]] global u32 dispatch(u32 *p, const u32 *ops, u32 n) {
    u32 result = 0;
    u32 t0 = p[0];
    u32 t1 = p[1];
    u32 t2 = p[2];
    u32 t3 = p[3];
    u32 t4 = p[4];
    u32 t5 = p[5];
    u32 t6 = p[6];
    while (n) {
        u32 x = *ops++;
        --n;
        switch (x & 15) {
            case 0: result = t0 + (result ^ (x >> 1)); break;
            case 1: result = t1 + combine(result + 1, x); break;
            case 2: result = t2 + (result ^ (x >> 3)) + 2; break;
            case 3: result = t3 + (result ^ (x >> 4)) + 3; break;
            case 4: result = t4 + combine(result + 4, x); break;
            case 5: result = t5 + (result ^ (x >> 6)) + 5; break;
            case 6: result = t6 + (result ^ (x >> 7)) + 6; break;
            case 7: result = t0 + combine(result + 7, x); break;
            case 8: result = t1 + (result ^ (x >> 1)) + 8; break;
            case 9: result = t2 + (result ^ (x >> 2)) + 9; break;
            default: result += x; break;
        }
    }
    return result;
}

global u32 state[7] = {13, 3, 51, 8, 22, 95, 2};
global u32 ops[11] = {0, 97, 162, 35, 68, 197, 134, 135, 392, 73, 222};
global i32 test_main() {
    return dispatch(state, ops, 11) != 262773u32;
}
