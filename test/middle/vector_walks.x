// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Loops as C programs write them: pointers that step past each element, and
// counters that fall. The elements of the two sides may differ in width.

typedef u8 *restrict bytes;
typedef const u8 *restrict source;
typedef const i16 *restrict halves;

[[noinline]] global void narrow_down(bytes to, halves from, i32 n) { for (i32 i = n; i > 0; i--) *to++ = (u8)*from++; }
[[noinline]] global void narrow_fixed(bytes to, halves from) { for (i32 i = 64; i > 0; i--) *to++ = (u8)*from++; }
[[noinline]] global void narrow_up(bytes to, halves from, i32 n) { for (i32 i = 0; i < n; i++) *to++ = (u8)*from++; }
[[noinline]] global void narrow_while(bytes to, halves from, u32 n) { while (n--) *to++ = (u8)*from++; }
[[noinline]] global void add_down(bytes to, source from, i32 n) { for (i32 i = n; i > 0; i--) *to++ = *from++ + 1; }
[[noinline]] global void add_unsigned(bytes to, source from, u32 n) { for (u32 i = n; i > 0; i--) *to++ = *from++ + 1; }
[[noinline]] global void widen_down(i16 *restrict to, source from, i32 n) { for (i32 i = n; i > 0; i--) *to++ = (i16)(*from++ - 128); }

// One source feeds three planes, a short counter runs them.
static i16 coefficients[64];
static u8 red[80], green[80], blue[80];
[[noinline]] global void planes(u8 at) {
    u8 *r = red + at, *g = green + at, *b = blue + at;
    const i16 *s = coefficients;
    for (u8 i = 64; i > 0; i--) { const u8 c = (u8)*s++; *r++ = c; *g++ = c; *b++ = c; }
}

static i16 input[80], wide[80];
static u8 output[80], small[80];
static void clear() { for (u32 i = 0; i < 80; ++i) { output[i] = 99; wide[i] = 99; } }
// What the first n elements hold, and that nothing stands behind them.
static u32 wrong(i32 n, u32 kind) {
    for (i32 i = 0; i < 80; ++i) {
        const u8 from = kind ? small[i] + 1 : (u8)input[i];
        if (output[i] != (i < n ? from : 99u8)) return 1;
    }
    return 0;
}

global i32 test_main() {
    for (i32 i = 0; i < 80; ++i) { input[i] = (i16)(i * 771 - 9000); small[i] = (u8)(i * 37 + 250); }
    for (i32 i = 0; i < 64; ++i) coefficients[i] = (i16)(i * 517);
    for (i32 n = -2; n < 70; n += 1 + n / 20) {
        clear(); narrow_down(output, input, n); if (wrong(n, 0)) return 1;
        clear(); narrow_up(output, input, n); if (wrong(n, 0)) return 2;
        clear(); add_down(output, small, n); if (wrong(n, 1)) return 3;
        clear(); widen_down(wide, small, n);
        for (i32 i = 0; i < 80; ++i) if (wide[i] != (i < n ? (i16)(small[i] - 128) : 99i16)) return 4;
        if (n < 0) continue;
        clear(); narrow_while(output, input, (u32)n); if (wrong(n, 0)) return 5;
        clear(); add_unsigned(output, small, (u32)n); if (wrong(n, 1)) return 6;
    }
    clear(); narrow_fixed(output, input); if (wrong(64, 0)) return 7;
    planes(3);
    for (i32 i = 0; i < 80; ++i) {
        const u8 c = i >= 3 && i < 67 ? (u8)coefficients[i - 3] : 0u8;
        if (red[i] != c || green[i] != c || blue[i] != c) return 8;
    }
    return 0;
}
global i32 test_entry() { return test_main(); }
