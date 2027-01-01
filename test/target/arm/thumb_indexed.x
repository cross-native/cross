// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 lookup(const i16 *words, const i8 *bytes, u32 *result, u32 k) {
    i32 sum = (i32)words[k] + (i32)bytes[k];
    result[k] = (u32)sum;
    return sum;
}

[[noinline]] global i32 mismatch(const u8 *p, u32 k) {
    return (i32)(i16)p[k];
}

global i16 words[3] = {7, 12, -21346};
global i8 bytes[3] = {-7, 113, -87};
global u32 result[3];
global volatile u32 index = 2;

[[noinline]] global i32 biased(u32 k) { return words[k - 257]; }
[[noinline]] global i32 masked(const i16 *a, u32 k) { return a[k & 1023]; }

global i32 test_main() {
    if (lookup(words, bytes, result, index) != -21433) return 1;
    if (result[2] != (u32)-21433 || result[1] != 0) return 2;
    if (mismatch((const u8 *)bytes, index) != 169) return 3;
    if (biased(index + 257) != -21346 || masked(words, 1024 + index) != -21346) return 4;
    return 0;
}
