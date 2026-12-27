// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Bytes and floats compete for the registers that calls preserve. A spilled
// byte is reloaded near a conversion that needs scratch registers.

[[noinline, abi("o32")]] global u32 sum(u32 tag, u32 n, u32 v0, u32 v1, u32 v2, u32 v3, u32 v4, u32 v5, u32 v6, u32 v7, u32 v8, u32 v9, u32 v10, u32 v11, u32 v12, u32 v13) {
    return tag + n + 3 * v0 + 5 * v1 + 7 * v2 + 9 * v3 + 11 * v4 + 13 * v5 + 15 * v6 + 17 * v7 + 19 * v8 + 21 * v9 + 23 * v10 + 25 * v11 + 27 * v12 + 29 * v13;
}

[[noinline, abi("o32")]] global u32 mixed(u32 a, u32 b, u32 c) {
    u32 x0 = (u8)(a * 5052 + c);
    f32 f0 = (f32)((c * 18256 ^ a) & 65535);
    u32 x1 = (u8)(b * 6294 + c);
    f32 f1 = (f32)((c * 30323 ^ b) & 65535);
    u32 x2 = (u8)(b * 12673 + c);
    f32 f2 = (f32)((c * 16830 ^ b) & 65535);
    u32 x3 = (u8)(b * 24175 + a);
    f32 f3 = (f32)((a * 46730 ^ b) & 65535);
    u32 x4 = (u8)(a * 27936 + b);
    f32 f4 = (f32)((b * 49985 ^ a) & 65535);
    u32 x5 = (u8)(b * 14580 + a);
    f32 f5 = (f32)((a * 37725 ^ b) & 65535);
    u32 x6 = (u8)(b * 42510 + a);
    f32 f6 = (f32)((a * 28286 ^ b) & 65535);
    u32 x7 = (u8)(c * 38362 + a);
    f32 f7 = (f32)((a * 36560 ^ c) & 65535);
    u32 x8 = (u8)(b * 26902 + a);
    f32 f8 = (f32)((a * 21445 ^ b) & 65535);
    u32 x9 = (u8)(c * 16806 + a);
    f32 f9 = (f32)((a * 35888 ^ c) & 65535);
    u32 x10 = (u8)(a * 35197 + c);
    f32 f10 = (f32)((c * 54897 ^ a) & 65535);
    u32 x11 = (u8)(b * 54045 + c);
    f32 f11 = (f32)((c * 19946 ^ b) & 65535);
    u32 x12 = (u8)(b * 16166 + c);
    f32 f12 = (f32)((c * 55403 ^ b) & 65535);
    u32 x13 = (u8)(a * 51180 + b);
    f32 f13 = (f32)((b * 9441 ^ a) & 65535);
    u32 x14 = (u8)(c * 23169 + b);
    f32 f14 = (f32)((b * 20463 ^ c) & 65535);
    u32 h = sum(c, 14, c, a, c, b, c, b, b, a, c, a, c, a, b, b);
    f32 delta = (f32)(h & 255);
    h = (h ^ x6) * 31 + (u32)(f6 + delta);
    h = (h ^ x3) * 31 + (u32)(f3 + delta);
    h = (h ^ x0) * 31 + (u32)(f0 + delta);
    h = (h ^ x4) * 31 + (u32)(f4 + delta);
    h = (h ^ x14) * 31 + (u32)(f14 + delta);
    h = (h ^ x12) * 31 + (u32)(f12 + delta);
    h = (h ^ x13) * 31 + (u32)(f13 + delta);
    h = (h ^ x7) * 31 + (u32)(f7 + delta);
    h = (h ^ x5) * 31 + (u32)(f5 + delta);
    h = (h ^ x2) * 31 + (u32)(f2 + delta);
    h = (h ^ x1) * 31 + (u32)(f1 + delta);
    h = (h ^ x8) * 31 + (u32)(f8 + delta);
    h = (h ^ x11) * 31 + (u32)(f11 + delta);
    h = (h ^ x9) * 31 + (u32)(f9 + delta);
    h = (h ^ x10) * 31 + (u32)(f10 + delta);
    return h;
}

global u32 test_entry() {
    if (mixed(1, 2, 3) != 111865202u32) return 1;
    if (mixed(5, 77, 1000) != 3752821926u32) return 2;
    if (mixed(0, 0, 0) != 1490537984u32) return 3;
    return 0;
}
