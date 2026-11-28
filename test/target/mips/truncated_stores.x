// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void write_word(in i32 *dst, in f32 value) {
    *dst = (i32)value;
}

[[noinline]] global void write_copies(in i32 *left, in i32 *right, in f64 value) {
    const i32 word = (i32)value;
    *left = word;
    *right = word;
}

[[noinline]] global i32 write_and_add(in i32 *dst, in f32 value) {
    const i32 word = (i32)value;
    *dst = word;
    return word + 1;
}

global u32 test_entry() {
    i32 left;
    i32 right;
    write_word(&left, -127.75f32);
    if (left != -127) return 1;
    write_copies(&left, &right, -2147483648.75f64);
    if (left != -2147483647 - 1 || right != left) return 2;
    if (write_and_add(&right, 31.625f32) != 32 || right != 31) return 3;
    return 0;
}
