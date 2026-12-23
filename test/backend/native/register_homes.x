// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that get no register of their own bank under register pressure,
// which MIPS may keep in a free register of the other bank where it would
// otherwise reload them from the frame (-fspill-to-registers): invariants
// read in a loop, a value defined in a loop and read after it, a
// loop-carried value, values that cross calls, doubles, and integers under
// general-register pressure. The data are small integers, so every result
// is exact. test_entry returns the number of wrong results; it runs with
// -fno-eval-calls.

global f32 home_samples[128];
global f32 home_factors[8];
global f64 home_wide[128];
global f64 home_wide_factors[4];
global u32 home_words[64];

// Three entry parameters stay invariant while each row's ten
// differences and their products fill the floating registers.
[[noinline, runtime_only]] global f32 scaled_rows(in f32 k0, in f32 k1, in f32 k2, in i32 rows) {
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 20;
        f32 d0 = home_samples[at] - home_samples[at + 1];
        f32 d1 = home_samples[at + 2] - home_samples[at + 3];
        f32 d2 = home_samples[at + 4] - home_samples[at + 5];
        f32 d3 = home_samples[at + 6] - home_samples[at + 7];
        f32 d4 = home_samples[at + 8] - home_samples[at + 9];
        f32 d5 = home_samples[at + 10] - home_samples[at + 11];
        f32 d6 = home_samples[at + 12] - home_samples[at + 13];
        f32 d7 = home_samples[at + 14] - home_samples[at + 15];
        f32 d8 = home_samples[at + 16] - home_samples[at + 17];
        f32 d9 = home_samples[at + 18] - home_samples[at + 19];
        f32 term = 0.0f32;
        if (k0 != 0.0f32) term += k0 * ((d0 * d1 + d2 * d3) + (d4 * d5 + d8 * d9));
        if (k1 != 0.0f32) term += k1 * ((d2 * d5 + d0 * d7) + (d1 * d6 + d3 * d8));
        if (k2 != 0.0f32) term += k2 * ((d4 * d7 + d3 * d6) + (d0 * d2 + d1 * d9));
        total += term;
    }
    return total;
}

// `lead` is defined early in each row and read only after the loop.
[[noinline, runtime_only]] global f32 last_row(in i32 rows) {
    f32 k0 = home_factors[3];
    f32 k1 = home_factors[4];
    f32 lead = 0.0f32;
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 16;
        lead = home_samples[at] * k0 + k1;
        f32 d0 = home_samples[at] - home_samples[at + 1];
        f32 d1 = home_samples[at + 2] - home_samples[at + 3];
        f32 d2 = home_samples[at + 4] - home_samples[at + 5];
        f32 d3 = home_samples[at + 6] - home_samples[at + 7];
        f32 d4 = home_samples[at + 8] - home_samples[at + 9];
        f32 d5 = home_samples[at + 10] - home_samples[at + 11];
        f32 d6 = home_samples[at + 12] - home_samples[at + 13];
        f32 d7 = home_samples[at + 14] - home_samples[at + 15];
        total += ((d0 * d1 + d2 * d3) + (d4 * d5 + d6 * d7)) * k1 +
            (d0 * d7 + d1 * d6) * k0 + (d2 * d5 + d3 * d4);
    }
    return lead * 3.0f32 + total;
}

// `slow` changes once in each row, beside the dense differences.
[[noinline, runtime_only]] global f32 carried(in i32 rows) {
    f32 k0 = home_factors[0];
    f32 k1 = home_factors[1];
    f32 k2 = home_factors[2];
    f32 slow = home_factors[5];
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 16;
        f32 d0 = home_samples[at] - home_samples[at + 1];
        f32 d1 = home_samples[at + 2] - home_samples[at + 3];
        f32 d2 = home_samples[at + 4] - home_samples[at + 5];
        f32 d3 = home_samples[at + 6] - home_samples[at + 7];
        f32 d4 = home_samples[at + 8] - home_samples[at + 9];
        f32 d5 = home_samples[at + 10] - home_samples[at + 11];
        f32 d6 = home_samples[at + 12] - home_samples[at + 13];
        f32 d7 = home_samples[at + 14] - home_samples[at + 15];
        total += k0 * ((d0 * d1 + d2 * d3) + d4 * d5) +
            k1 * ((d6 * d7 + d0 * d2) + d1 * d3) +
            k2 * ((d4 * d6 + d5 * d7) + d0 * d7);
        slow = slow + d0 - d1;
    }
    return slow * 5.0f32 + total;
}

// A weak callee changes every register its ABI lets it change.
[[noinline, runtime_only, weak]] global f32 nudge(in f32 value) { return value + 1.0f32; }

// Sixteen invariants live across the call in each row, more than the
// preserved floating registers hold, and each is read three times per row.
[[noinline, runtime_only]] global f32 across_calls(in i32 rows) {
    f32 a0 = home_samples[40];
    f32 a1 = home_samples[41];
    f32 a2 = home_samples[42];
    f32 a3 = home_samples[43];
    f32 a4 = home_samples[44];
    f32 a5 = home_samples[45];
    f32 a6 = home_samples[46];
    f32 a7 = home_samples[47];
    f32 a8 = home_samples[48];
    f32 a9 = home_samples[49];
    f32 a10 = home_samples[50];
    f32 a11 = home_samples[51];
    f32 a12 = home_samples[52];
    f32 a13 = home_samples[53];
    f32 a14 = home_samples[54];
    f32 a15 = home_samples[55];
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        total = nudge(total);
        total += (a0 * a1 + a2 * a3) + (a4 * a5 + a6 * a7);
        total += (a8 * a9 + a10 * a11) + (a12 * a13 + a14 * a15);
        total += (a0 * a15 + a1 * a14) + (a2 * a13 + a3 * a12);
        total += (a4 * a11 + a5 * a10) + (a6 * a9 + a7 * a8);
        total += (a0 * a8 + a1 * a9) + (a2 * a10 + a3 * a11);
        total += (a4 * a12 + a5 * a13) + (a6 * a14 + a7 * a15);
    }
    return total;
}

// scaled_rows with doubles: an FR=0 double needs two moves each way and
// keeps its frame home.
[[noinline, runtime_only]] global f64 wide_rows(in i32 rows) {
    f64 k0 = home_wide_factors[0];
    f64 k1 = home_wide_factors[1];
    f64 k2 = home_wide_factors[2];
    f64 total = 0.0;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 20;
        f64 d0 = home_wide[at] - home_wide[at + 1];
        f64 d1 = home_wide[at + 2] - home_wide[at + 3];
        f64 d2 = home_wide[at + 4] - home_wide[at + 5];
        f64 d3 = home_wide[at + 6] - home_wide[at + 7];
        f64 d4 = home_wide[at + 8] - home_wide[at + 9];
        f64 d5 = home_wide[at + 10] - home_wide[at + 11];
        f64 d6 = home_wide[at + 12] - home_wide[at + 13];
        f64 d7 = home_wide[at + 14] - home_wide[at + 15];
        f64 d8 = home_wide[at + 16] - home_wide[at + 17];
        f64 d9 = home_wide[at + 18] - home_wide[at + 19];
        f64 term = 0.0;
        if (k0 != 0.0) term += k0 * ((d0 * d1 + d2 * d3) + (d4 * d5 + d8 * d9));
        if (k1 != 0.0) term += k1 * ((d2 * d5 + d0 * d7) + (d1 * d6 + d3 * d8));
        if (k2 != 0.0) term += k2 * ((d4 * d7 + d3 * d6) + (d0 * d2 + d1 * d9));
        total += term;
    }
    return total;
}

// Twenty-four invariant doubles beside each row's eight differences, more
// than even 32 64-bit FPRs hold, each read once per row.
[[noinline, runtime_only]] global f64 wide_many(in i32 rows) {
    f64 c0 = home_wide[100];
    f64 c1 = home_wide[101];
    f64 c2 = home_wide[102];
    f64 c3 = home_wide[103];
    f64 c4 = home_wide[104];
    f64 c5 = home_wide[105];
    f64 c6 = home_wide[106];
    f64 c7 = home_wide[107];
    f64 c8 = home_wide[108];
    f64 c9 = home_wide[109];
    f64 c10 = home_wide[110];
    f64 c11 = home_wide[111];
    f64 c12 = home_wide[112];
    f64 c13 = home_wide[113];
    f64 c14 = home_wide[114];
    f64 c15 = home_wide[115];
    f64 c16 = home_wide[116];
    f64 c17 = home_wide[117];
    f64 c18 = home_wide[118];
    f64 c19 = home_wide[119];
    f64 c20 = home_wide[120];
    f64 c21 = home_wide[121];
    f64 c22 = home_wide[122];
    f64 c23 = home_wide[123];
    f64 total = 0.0;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 16;
        f64 d0 = home_wide[at] - home_wide[at + 1];
        f64 d1 = home_wide[at + 2] - home_wide[at + 3];
        f64 d2 = home_wide[at + 4] - home_wide[at + 5];
        f64 d3 = home_wide[at + 6] - home_wide[at + 7];
        f64 d4 = home_wide[at + 8] - home_wide[at + 9];
        f64 d5 = home_wide[at + 10] - home_wide[at + 11];
        f64 d6 = home_wide[at + 12] - home_wide[at + 13];
        f64 d7 = home_wide[at + 14] - home_wide[at + 15];
        total += ((d0 * c0 + d1 * c1) + (d2 * c2 + d3 * c3)) +
            ((d4 * c4 + d5 * c5) + (d6 * c6 + d7 * c7));
        total += ((d0 * c8 + d1 * c9) + (d2 * c10 + d3 * c11)) +
            ((d4 * c12 + d5 * c13) + (d6 * c14 + d7 * c15));
        total += ((d0 * c16 + d1 * c17) + (d2 * c18 + d3 * c19)) +
            ((d4 * c20 + d5 * c21) + (d6 * c22 + d7 * c23));
    }
    return total;
}

// Twenty carried words and six invariants that the loop reads once each;
// an integer lives in an FPR only in a function with floating values,
// since one without them may run with the FPU disabled.
[[noinline, runtime_only]] global u32 word_mix(in u32 count) {
    f32 bias = home_factors[7];
    u32 k0 = home_words[40] * 3u32;
    u32 k1 = home_words[41] * 4u32;
    u32 k2 = home_words[42] * 5u32;
    u32 k3 = home_words[43] * 6u32;
    u32 k4 = home_words[44] * 7u32;
    u32 k5 = home_words[45] * 8u32;
    u32 a0 = home_words[0];
    u32 a1 = home_words[1];
    u32 a2 = home_words[2];
    u32 a3 = home_words[3];
    u32 a4 = home_words[4];
    u32 a5 = home_words[5];
    u32 a6 = home_words[6];
    u32 a7 = home_words[7];
    u32 a8 = home_words[8];
    u32 a9 = home_words[9];
    u32 a10 = home_words[10];
    u32 a11 = home_words[11];
    u32 a12 = home_words[12];
    u32 a13 = home_words[13];
    u32 a14 = home_words[14];
    u32 a15 = home_words[15];
    u32 a16 = home_words[16];
    u32 a17 = home_words[17];
    u32 a18 = home_words[18];
    u32 a19 = home_words[19];
    for (u32 i = 0u32; i < count; ++i) {
        a0 = (a0 ^ (a1 >> 3u32)) + (a0 << 5u32);
        a1 = (a1 ^ (a2 >> 3u32)) + (a1 << 5u32);
        a2 = (a2 ^ (a3 >> 3u32)) + (a2 << 5u32);
        a3 = (a3 ^ (a4 >> 3u32)) + (a3 << 5u32);
        a4 = (a4 ^ (a5 >> 3u32)) + (a4 << 5u32);
        a5 = (a5 ^ (a6 >> 3u32)) + (a5 << 5u32);
        a6 = (a6 ^ (a7 >> 3u32)) + (a6 << 5u32);
        a7 = (a7 ^ (a8 >> 3u32)) + (a7 << 5u32);
        a8 = (a8 ^ (a9 >> 3u32)) + (a8 << 5u32);
        a9 = (a9 ^ (a10 >> 3u32)) + (a9 << 5u32);
        a10 = (a10 ^ (a11 >> 3u32)) + (a10 << 5u32);
        a11 = (a11 ^ (a12 >> 3u32)) + (a11 << 5u32);
        a12 = (a12 ^ (a13 >> 3u32)) + (a12 << 5u32);
        a13 = (a13 ^ (a14 >> 3u32)) + (a13 << 5u32);
        a14 = (a14 ^ (a15 >> 3u32)) + (a14 << 5u32);
        a15 = (a15 ^ (a16 >> 3u32)) + (a15 << 5u32);
        a16 = (a16 ^ (a17 >> 3u32)) + (a16 << 5u32);
        a17 = (a17 ^ (a18 >> 3u32)) + (a17 << 5u32);
        a18 = (a18 ^ (a19 >> 3u32)) + (a18 << 5u32);
        a19 = (a19 ^ (a0 >> 3u32)) + (a19 << 5u32) + i + k0;
        a7 = a7 + k1;
        a3 = a3 ^ k2;
        a11 = a11 + k3;
        a13 = a13 ^ k4;
        a1 = a1 + k5;
    }
    u32 sum = k0 + k1 * 3u32 + k2 * 5u32 + k3 * 7u32 + k4 * 9u32 + k5 * 11u32;
    return ((a0 ^ a1 ^ a2 ^ a3 ^ a4 ^ a5 ^ a6 ^ a7 ^ a8 ^ a9 ^ a10 ^ a11 ^ a12 ^ a13 ^ a14 ^ a15 ^
             a16 ^ a17 ^ a18 ^ a19) ^ sum) + (bias != 0.0f32 ? 5u32 : 0u32);
}

// Only direct calls reach private_rows, so a call to it keeps every
// register that its body leaves unchanged (-fipa-ra): its factors take
// home registers only among those it saves or changes anyway, and the
// words of keeps_words stay where they would without home registers.
[[noinline, runtime_only]] f32 private_rows(in i32 rows) {
    f32 k0 = home_factors[3];
    f32 k1 = home_factors[4];
    f32 k2 = home_factors[5];
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 20;
        f32 d0 = home_samples[at] - home_samples[at + 1];
        f32 d1 = home_samples[at + 2] - home_samples[at + 3];
        f32 d2 = home_samples[at + 4] - home_samples[at + 5];
        f32 d3 = home_samples[at + 6] - home_samples[at + 7];
        f32 d4 = home_samples[at + 8] - home_samples[at + 9];
        f32 d5 = home_samples[at + 10] - home_samples[at + 11];
        f32 d6 = home_samples[at + 12] - home_samples[at + 13];
        f32 d7 = home_samples[at + 14] - home_samples[at + 15];
        f32 d8 = home_samples[at + 16] - home_samples[at + 17];
        f32 d9 = home_samples[at + 18] - home_samples[at + 19];
        f32 term = 0.0f32;
        if (k0 != 0.0f32) term += k0 * ((d0 * d1 + d2 * d3) + (d4 * d5 + d8 * d9));
        if (k1 != 0.0f32) term += k1 * ((d2 * d5 + d0 * d7) + (d1 * d6 + d3 * d8));
        if (k2 != 0.0f32) term += k2 * ((d4 * d7 + d3 * d6) + (d0 * d2 + d1 * d9));
        total += term;
    }
    return total;
}

[[noinline, runtime_only]] global f32 keeps_words(in i32 rows) {
    u32 w0 = home_words[20];
    u32 w1 = home_words[21];
    u32 w2 = home_words[22];
    u32 w3 = home_words[23];
    u32 w4 = home_words[24];
    u32 w5 = home_words[25];
    f32 total = private_rows(rows);
    u32 mix = ((w0 + w1 * 3u32) ^ (w2 + w3 * 5u32)) + (w4 ^ w5);
    return total + (f32)(i32)(mix & 1023u32);
}

[[noinline, runtime_only]] global u32 test_entry() {
    for (i32 i = 0; i < 128; ++i) {
        home_samples[i] = (f32)((i * 7 + 3) % 11) - 5.0f32;
        home_wide[i] = (f64)((i * 5 + 1) % 9) - 4.0;
    }
    home_factors[0] = 2.0f32;
    home_factors[1] = -3.0f32;
    home_factors[2] = 1.0f32;
    home_factors[3] = 3.0f32;
    home_factors[4] = -2.0f32;
    home_factors[5] = 4.0f32;
    home_factors[6] = 0.0f32;
    home_factors[7] = 5.0f32;
    home_wide_factors[0] = -2.0;
    home_wide_factors[1] = 3.0;
    home_wide_factors[2] = 1.0;
    home_wide_factors[3] = 0.0;
    for (u32 i = 0u32; i < 64u32; ++i) home_words[i] = i * 2654435761u32 + 12345u32;
    u32 errors = 0u32;
    if (scaled_rows(home_factors[0], home_factors[1], home_factors[2], 6) != -88.0f32) ++errors;
    if (last_row(6) != 451.0f32) ++errors;
    if (carried(6) != 735.0f32) ++errors;
    if (across_calls(5) != -180.0f32) ++errors;
    if (wide_rows(6) != -1203.0) ++errors;
    if (wide_many(5) != -123.0) ++errors;
    if (word_mix(9u32) != 0xbbc7670bu32) ++errors;
    if (keeps_words(6) != 310.0f32) ++errors;
    return errors;
}

// AArch64 runs the checks through test_main.
global u32 test_main() { return test_entry(); }
