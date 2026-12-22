// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Every pair trades places on the loop's edge, with more values than one
// kind of register can hold, or with none of that kind left over.
#define EXCHANGE(type, x, y) { const type t = x; x = y; y = t; }

[[noinline]] static u32 words(u32 n, const u32 *p) {
    u32 v0 = p[0], v1 = p[1], v2 = p[2], v3 = p[3], v4 = p[4], v5 = p[5];
    u32 v6 = p[6], v7 = p[7], v8 = p[8], v9 = p[9], v10 = p[10], v11 = p[11];
    u32 v12 = p[12], v13 = p[13], v14 = p[14], v15 = p[15], v16 = p[16], v17 = p[17];
    u32 v18 = p[18], v19 = p[19], v20 = p[20], v21 = p[21], v22 = p[22], v23 = p[23];
    u32 v24 = p[24], v25 = p[25], v26 = p[26];
    while (n--) {
        EXCHANGE(u32, v0, v1);
        EXCHANGE(u32, v2, v3);
        EXCHANGE(u32, v4, v5);
        EXCHANGE(u32, v6, v7);
        EXCHANGE(u32, v8, v9);
        EXCHANGE(u32, v10, v11);
        EXCHANGE(u32, v12, v13);
        EXCHANGE(u32, v14, v15);
        EXCHANGE(u32, v16, v17);
        EXCHANGE(u32, v18, v19);
        EXCHANGE(u32, v20, v21);
        EXCHANGE(u32, v22, v23);
        EXCHANGE(u32, v24, v25);
    }
    u32 sum = 0;
    sum = sum * 3 + v0;
    sum = sum * 3 + v1;
    sum = sum * 3 + v2;
    sum = sum * 3 + v3;
    sum = sum * 3 + v4;
    sum = sum * 3 + v5;
    sum = sum * 3 + v6;
    sum = sum * 3 + v7;
    sum = sum * 3 + v8;
    sum = sum * 3 + v9;
    sum = sum * 3 + v10;
    sum = sum * 3 + v11;
    sum = sum * 3 + v12;
    sum = sum * 3 + v13;
    sum = sum * 3 + v14;
    sum = sum * 3 + v15;
    sum = sum * 3 + v16;
    sum = sum * 3 + v17;
    sum = sum * 3 + v18;
    sum = sum * 3 + v19;
    sum = sum * 3 + v20;
    sum = sum * 3 + v21;
    sum = sum * 3 + v22;
    sum = sum * 3 + v23;
    sum = sum * 3 + v24;
    sum = sum * 3 + v25;
    sum = sum * 3 + v26;
    return sum;
}

[[noinline]] static f64 doubles(u32 n, const f64 *p) {
    f64 v0 = p[0], v1 = p[1], v2 = p[2], v3 = p[3], v4 = p[4], v5 = p[5];
    f64 v6 = p[6], v7 = p[7], v8 = p[8], v9 = p[9], v10 = p[10], v11 = p[11];
    f64 v12 = p[12], v13 = p[13];
    while (n--) {
        EXCHANGE(f64, v0, v1);
        EXCHANGE(f64, v2, v3);
        EXCHANGE(f64, v4, v5);
        EXCHANGE(f64, v6, v7);
        EXCHANGE(f64, v8, v9);
        EXCHANGE(f64, v10, v11);
        EXCHANGE(f64, v12, v13);
    }
    f64 sum = 0.0;
    sum = sum * 3.0 + v0;
    sum = sum * 3.0 + v1;
    sum = sum * 3.0 + v2;
    sum = sum * 3.0 + v3;
    sum = sum * 3.0 + v4;
    sum = sum * 3.0 + v5;
    sum = sum * 3.0 + v6;
    sum = sum * 3.0 + v7;
    sum = sum * 3.0 + v8;
    sum = sum * 3.0 + v9;
    sum = sum * 3.0 + v10;
    sum = sum * 3.0 + v11;
    sum = sum * 3.0 + v12;
    sum = sum * 3.0 + v13;
    return sum;
}

[[noinline]] static f64 many_doubles(u32 n, const f64 *p) {
    f64 v0 = p[0], v1 = p[1], v2 = p[2], v3 = p[3], v4 = p[4], v5 = p[5];
    f64 v6 = p[6], v7 = p[7], v8 = p[8], v9 = p[9], v10 = p[10], v11 = p[11];
    f64 v12 = p[12], v13 = p[13], v14 = p[14], v15 = p[15], v16 = p[16], v17 = p[17];
    f64 v18 = p[18], v19 = p[19], v20 = p[20], v21 = p[21], v22 = p[22], v23 = p[23];
    f64 v24 = p[24], v25 = p[25], v26 = p[26], v27 = p[27], v28 = p[28], v29 = p[29];
    f64 v30 = p[30], v31 = p[31], v32 = p[32];
    while (n--) {
        EXCHANGE(f64, v0, v1);
        EXCHANGE(f64, v2, v3);
        EXCHANGE(f64, v4, v5);
        EXCHANGE(f64, v6, v7);
        EXCHANGE(f64, v8, v9);
        EXCHANGE(f64, v10, v11);
        EXCHANGE(f64, v12, v13);
        EXCHANGE(f64, v14, v15);
        EXCHANGE(f64, v16, v17);
        EXCHANGE(f64, v18, v19);
        EXCHANGE(f64, v20, v21);
        EXCHANGE(f64, v22, v23);
        EXCHANGE(f64, v24, v25);
        EXCHANGE(f64, v26, v27);
        EXCHANGE(f64, v28, v29);
        EXCHANGE(f64, v30, v31);
    }
    f64 sum = 0.0;
    sum = sum * 3.0 + v0;
    sum = sum * 3.0 + v1;
    sum = sum * 3.0 + v2;
    sum = sum * 3.0 + v3;
    sum = sum * 3.0 + v4;
    sum = sum * 3.0 + v5;
    sum = sum * 3.0 + v6;
    sum = sum * 3.0 + v7;
    sum = sum * 3.0 + v8;
    sum = sum * 3.0 + v9;
    sum = sum * 3.0 + v10;
    sum = sum * 3.0 + v11;
    sum = sum * 3.0 + v12;
    sum = sum * 3.0 + v13;
    sum = sum * 3.0 + v14;
    sum = sum * 3.0 + v15;
    sum = sum * 3.0 + v16;
    sum = sum * 3.0 + v17;
    sum = sum * 3.0 + v18;
    sum = sum * 3.0 + v19;
    sum = sum * 3.0 + v20;
    sum = sum * 3.0 + v21;
    sum = sum * 3.0 + v22;
    sum = sum * 3.0 + v23;
    sum = sum * 3.0 + v24;
    sum = sum * 3.0 + v25;
    sum = sum * 3.0 + v26;
    sum = sum * 3.0 + v27;
    sum = sum * 3.0 + v28;
    sum = sum * 3.0 + v29;
    sum = sum * 3.0 + v30;
    sum = sum * 3.0 + v31;
    sum = sum * 3.0 + v32;
    return sum;
}

global volatile u32 rounds = 3;

global u32 test() {
    u32 w[27];
    f64 d[33];
    for (u32 i = 0; i < 27; ++i) w[i] = i * i + 1;
    for (u32 i = 0; i < 33; ++i) d[i] = (f64)(i & 3);
    u32 even = 0, odd = 0;
    f64 low = 0.0, high = 0.0, all = 0.0;
    // An odd number of rounds exchanges every pair once.
    for (u32 i = 0; i < 27; ++i) {
        even = even * 3 + w[i];
        odd = odd * 3 + w[i == 26 ? i : i ^ 1];
    }
    for (u32 i = 0; i < 14; ++i) {
        low = low * 3.0 + d[i];
        high = high * 3.0 + d[i ^ 1];
    }
    for (u32 i = 0; i < 33; ++i) all = all * 3.0 + d[i == 32 ? i : i ^ 1];
    if (words(rounds, &w[0]) != odd || words(rounds + 1, &w[0]) != even) return 1;
    if (doubles(rounds, &d[0]) != high || doubles(rounds + 1, &d[0]) != low) return 2;
    if (many_doubles(rounds, &d[0]) != all) return 3;
    return 0;
}
