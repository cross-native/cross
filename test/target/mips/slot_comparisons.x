// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 reg_s(in u32 flag, in i32 x, in i32 y, in u32 *p) {
    if (flag == 0) return 27;
    if (x < y) return *p;
    return 9;
}

[[noinline]] global u32 reg_u(in u32 flag, in u32 x, in u32 y, in u32 *p) {
    if (flag == 0) return 27;
    if (x < y) return *p;
    return 9;
}

[[noinline]] global u32 imm_s(in u32 flag, in i32 x, in u32 *p) {
    if (flag == 0) return 27;
    if (x < -123) return *p;
    return 9;
}

[[noinline]] global u32 imm_u(in u32 flag, in u32 x, in u32 *p) {
    if (flag == 0) return 27;
    if (x < 32767) return *p;
    return 9;
}

[[noinline]] global u32 guarded(in u32 gate, in u16 i, in u32 *p) {
    if (gate == 0) return 27;
    return p[i] + 9;
}

[[noinline]] global u32 split(in u32 gate, in u32 i, in u32 j) {
    if (gate == 0) return j;
    return (u32)(i >= j);
}

[[noinline]] global u32 wide_sum(in u32 flag, in u8 x, in u32 *p) {
    if (flag != 0) { *p = x + 7u32; return 9; }
    return 27;
}

[[noinline]] global u32 limit(in u32 flag, in u32 *p, in u32 x) {
    u32 value = *p;
    if (flag != 0) {
        if (value < x) return 9;
        return 10;
    }
    return value;
}

[[noinline]] global u32 other_edge(in u32 flag, in u32 x, in u32 y, in volatile u32 *p) {
    u32 keep = *p;
    if (flag != 0) return (u32)(x >= y);
    return keep;
}

[[noinline]] global u32 chain(in i32 x, in i32 y, in u32 z, in u32 *p) {
    if (x < y) {
        if (z < 113) return *p;
        return 37;
    }
    return 51;
}

global u32 test_entry() {
    u32 data[3] = {65, 1024, 42};
    if (reg_s(0, -1, 0, data) != 27 || reg_s(1, -1, 0, data) != 65 ||
        reg_s(1, 0, 0, data) != 9) return 1;
    if (reg_u(0, 1, 2, data) != 27 || reg_u(1, 0xffffffffu32, 0, data) != 9 ||
        reg_u(1, 0, 0xffffffffu32, data) != 65) return 2;
    if (imm_s(0, -124, data) != 27 || imm_s(1, -124, data) != 65 ||
        imm_s(1, -123, data) != 9) return 3;
    if (imm_u(0, 0, data) != 27 || imm_u(1, 32766, data) != 65 ||
        imm_u(1, 32767, data) != 9) return 4;
    if (chain(-1, 0, 112, data) != 65 || chain(-1, 0, 113, data) != 37 ||
        chain(1, 0, 112, data) != 51) return 5;
    if (limit(0, data, 66) != 65 || limit(1, data, 65) != 10 ||
        limit(1, data, 66) != 9) return 6;
    if (split(0, 1, 77) != 77 || split(1, 77, 77) != 1 || split(1, 1, 77) != 0 ||
        other_edge(0, 1, 2, data) != 65 || other_edge(1, 1, 2, data) != 0 ||
        other_edge(1, 2, 1, data) != 1) return 7;
    if (guarded(0, 65535, data) != 27 || guarded(1, 2, data) != 51 ||
        guarded(1, 1, data) != 1033) return 8;
    if (wide_sum(0, 255, data) != 27 || data[0] != 65 ||
        wide_sum(1, 255, data) != 9 || data[0] != 262) return 9;
    return 0;
}
