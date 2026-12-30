// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// More values than registers, but each loop reads only half of them. The
// others can wait in memory until their loop comes.
[[noinline]] global u32 narrow(in u32 *p, in i32 n, in const u32 *s) {
    u32 x = 0u32;
    const u32 a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3], a4 = s[4], a5 = s[5], a6 = s[6], a7 = s[7];
    const u32 b0 = s[8], b1 = s[9], b2 = s[10], b3 = s[11], b4 = s[12], b5 = s[13], b6 = s[14], b7 = s[15];
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ a0) + a1;
        x = (x + a2) * a3;
        x = (x * a4) - a5;
        x = (x - a6) | a7;
        p[i] = x;
    }
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ b0) + b1;
        x = (x + b2) * b3;
        x = (x * b4) - b5;
        x = (x - b6) | b7;
        p[i] = x;
    }
    return p[0] + a0 + b7;
}

[[noinline]] global u32 wide(in u32 *p, in i32 n, in const u32 *s) {
    u32 x = 0u32;
    const u32 a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3], a4 = s[4], a5 = s[5], a6 = s[6], a7 = s[7], a8 = s[8], a9 = s[9];
    const u32 a10 = s[10], a11 = s[11], a12 = s[12], a13 = s[13], a14 = s[14], a15 = s[15], a16 = s[16], a17 = s[17];
    const u32 b0 = s[18], b1 = s[19], b2 = s[20], b3 = s[21], b4 = s[22], b5 = s[23], b6 = s[24], b7 = s[25], b8 = s[26], b9 = s[27];
    const u32 b10 = s[28], b11 = s[29], b12 = s[30], b13 = s[31], b14 = s[32], b15 = s[33], b16 = s[34], b17 = s[35];
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ a0) + a1;
        x = (x + a2) * a3;
        x = (x * a4) - a5;
        x = (x - a6) | a7;
        x = (x | a8) & a9;
        x = (x & a10) ^ a11;
        x = (x ^ a12) + a13;
        x = (x + a14) * a15;
        x = (x * a16) - a17;
        p[i] = x;
    }
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ b0) + b1;
        x = (x + b2) * b3;
        x = (x * b4) - b5;
        x = (x - b6) | b7;
        x = (x | b8) & b9;
        x = (x & b10) ^ b11;
        x = (x ^ b12) + b13;
        x = (x + b14) * b15;
        x = (x * b16) - b17;
        p[i] = x;
    }
    return p[0] + a0 + b17;
}

// The same with every value read where it is used.
[[noinline]] global u32 narrow_plain(in u32 *p, in i32 n, in const volatile u32 *s) {
    u32 x = 0u32;
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ s[0]) + s[1];
        x = (x + s[2]) * s[3];
        x = (x * s[4]) - s[5];
        x = (x - s[6]) | s[7];
        p[i] = x;
    }
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ s[8]) + s[9];
        x = (x + s[10]) * s[11];
        x = (x * s[12]) - s[13];
        x = (x - s[14]) | s[15];
        p[i] = x;
    }
    return p[0] + s[0] + s[15];
}

// The same with every value read where it is used.
[[noinline]] global u32 wide_plain(in u32 *p, in i32 n, in const volatile u32 *s) {
    u32 x = 0u32;
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ s[0]) + s[1];
        x = (x + s[2]) * s[3];
        x = (x * s[4]) - s[5];
        x = (x - s[6]) | s[7];
        x = (x | s[8]) & s[9];
        x = (x & s[10]) ^ s[11];
        x = (x ^ s[12]) + s[13];
        x = (x + s[14]) * s[15];
        x = (x * s[16]) - s[17];
        p[i] = x;
    }
    for (i32 i = 0; i < n; ++i) {
        x += p[i];
        x = (x ^ s[18]) + s[19];
        x = (x + s[20]) * s[21];
        x = (x * s[22]) - s[23];
        x = (x - s[24]) | s[25];
        x = (x | s[26]) & s[27];
        x = (x & s[28]) ^ s[29];
        x = (x ^ s[30]) + s[31];
        x = (x + s[32]) * s[33];
        x = (x * s[34]) - s[35];
        p[i] = x;
    }
    return p[0] + s[0] + s[35];
}

[[noinline, runtime_only]] global u32 step(in u32 x) { return x * 5u32 + 1u32; }

// The values cross the calls of the first loop without being read there.
[[noinline]] global u32 called(in u32 n, in const u32 *s) {
    const u32 a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7], i = s[8], j = s[9];
    u32 sum = a;
    for (u32 k = 0u32; k < n; ++k) sum = step(sum) ^ k;
    for (u32 k = 0u32; k < n; ++k) sum = ((((sum + b) ^ c) * d + e) ^ f) * g + (h ^ i) * j;
    return sum + a + b + c + d + e + f + g + h + i + j;
}

[[noinline]] global u32 called_plain(in u32 n, in const volatile u32 *s) {
    u32 sum = s[0];
    for (u32 k = 0u32; k < n; ++k) sum = step(sum) ^ k;
    for (u32 k = 0u32; k < n; ++k) sum = ((((sum + s[1]) ^ s[2]) * s[3] + s[4]) ^ s[5]) * s[6] + (s[7] ^ s[8]) * s[9];
    for (u32 k = 0u32; k < 10u32; ++k) sum += s[k];
    return sum;
}

static u32 seeds[36], left[8], right[8];

void fill(in u32 seed) {
    for (u32 i = 0u32; i < 36u32; ++i) {
        seed = seed * 1103515245u32 + 12345u32;
        seeds[i] = seed ^ (seed >> 16);
    }
    for (u32 i = 0u32; i < 8u32; ++i) left[i] = right[i] = seeds[i] + i;
}

u32 differences() {
    u32 count = 0u32;
    for (u32 i = 0u32; i < 8u32; ++i) if (left[i] != right[i]) ++count;
    return count;
}

global u32 test_entry() {
    for (u32 seed = 1u32; seed < 20u32; ++seed) {
        const i32 n = (i32)(seed % 9u32);
        fill(seed);
        if (narrow(left, n, seeds) != narrow_plain(right, n, seeds) || differences() != 0u32) return 1;
        fill(seed + 100u32);
        if (wide(left, n, seeds) != wide_plain(right, n, seeds) || differences() != 0u32) return 2;
        if (called((u32)n, seeds) != called_plain((u32)n, seeds)) return 3;
    }
    return 0;
}

global u32 test_main() { return test_entry(); }
