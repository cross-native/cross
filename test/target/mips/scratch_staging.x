// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef CALL_ABI
#define CALL_ABI "o32"
#endif

// Volatile reads keep the two groups of loads separate. The first group
// spills; the independent second group can still use t2 and t3.
[[abi(CALL_ABI), noinline]]
global u32 staged_loads(in const volatile u32 *data, in u32 choice,
                          in volatile u32 *answer) {
    u32 x0 = data[0];
    u32 x1 = data[1];
    u32 x2 = data[2];
    u32 x3 = data[3];
    u32 x4 = data[4];
    u32 x5 = data[5];
    u32 x6 = data[6];
    u32 x7 = data[7];
    u32 x8 = data[8];
    u32 x9 = data[9];
    u32 x10 = data[10];
    u32 x11 = data[11];
    u32 x12 = data[12];
    u32 x13 = data[13];
    u32 x14 = data[14];
    u32 x15 = data[15];
    u32 x16 = data[16];
    u32 x17 = data[17];
    u32 x18 = data[18];
    u32 x19 = data[19];
    u32 x20 = data[20];
    u32 first = data[21];
    u32 second = data[22];
    answer[0] = choice ? first : second;

    u32 sum = x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7 + x8 + x9 + x10 + x11 + x12 + x13 +
           x14 + x15 + x16 + x17 + x18 + x19 + x20;

    u32 y0 = data[0];
    u32 y1 = data[1];
    u32 y2 = data[2];
    u32 y3 = data[3];
    u32 y4 = data[4];
    u32 y5 = data[5];
    u32 y6 = data[6];
    u32 y7 = data[7];
    u32 y8 = data[8];
    u32 y9 = data[9];
    u32 y10 = data[10];
    u32 y11 = data[11];
    u32 y12 = data[12];
    u32 y13 = data[13];
    u32 y14 = data[14];

    answer[1] = sum;
    return sum ^ (y0 + y1 + y2 + y3 + y4 + y5 + y6 + y7 + y8 + y9 + y10 + y11 + y12 + y13 + y14);
}

// The select's result stays live past the two groups. On MIPS32r2 it is
// staged through t2, which also holds unrelated values elsewhere here.
[[abi(CALL_ABI), noinline]]
global u32 staged_select(in const volatile u32 *data,
                          in volatile u32 *answer) {
    u32 x0 = data[0];
    u32 x1 = data[1];
    u32 x2 = data[2];
    u32 x3 = data[3];
    u32 x4 = data[4];
    u32 x5 = data[5];
    u32 x6 = data[6];
    u32 x7 = data[7];
    u32 x8 = data[8];
    u32 x9 = data[9];
    u32 x10 = data[10];
    u32 x11 = data[11];
    u32 x12 = data[12];
    u32 x13 = data[13];
    u32 x14 = data[14];
    u32 x15 = data[15];
    u32 x16 = data[16];
    u32 x17 = data[17];
    u32 a = data[18];
    u32 b = data[19];
    u32 c = data[20];
    u32 selected = c ? a : b;
    answer[0] = c;

    u32 sum = (a ^ b ^ c) + x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7 + x8 + x9 + x10 + x11 +
           x12 + x13 + x14 + x15 + x16 + x17;

    u32 y0 = data[0];
    u32 y1 = data[1];
    u32 y2 = data[2];
    u32 y3 = data[3];
    u32 y4 = data[4];
    u32 y5 = data[5];
    u32 y6 = data[6];
    u32 y7 = data[7];
    u32 y8 = data[8];
    u32 y9 = data[9];
    u32 y10 = data[10];
    u32 y11 = data[11];
    u32 y12 = data[12];
    u32 y13 = data[13];
    u32 y14 = data[14];

    answer[1] = sum;
    return sum ^ selected ^ (y0 + y1 + y2 + y3 + y4 + y5 + y6 + y7 + y8 + y9 + y10 + y11 +
           y12 + y13 + y14);
}

[[abi(CALL_ABI)]]
global u32 test_entry() {
    u32 data[23];
    u32 answer[2];
    for (u32 seed = 1u32; seed <= 3u32; ++seed) {
        for (u32 i = 0u32; i < 23u32; ++i) {
            data[i] = 0xc013800bu32 * (i + seed);
        }
        data[20] = seed & 1u32;
        u32 late = 0u32;
        for (u32 i = 0u32; i < 15u32; ++i) late += data[i];
        u32 early = late;
        for (u32 i = 15u32; i < 21u32; ++i) early += data[i];
        u32 actual = staged_loads(data, seed & 1u32, answer);
        if (actual != (early ^ late) || answer[1] != early ||
            answer[0] != data[22u32 - (seed & 1u32)]) return 1u32;

        u32 select_sum = late + data[15] + data[16] + data[17] +
                         (data[18] ^ data[19] ^ data[20]);
        u32 selected = data[20] != 0u32 ? data[18] : data[19];
        actual = staged_select(data, answer);
        if (actual != (select_sum ^ selected ^ late) ||
            answer[0] != data[20] || answer[1] != select_sum) return 2u32;
    }
    return 0u32;
}
