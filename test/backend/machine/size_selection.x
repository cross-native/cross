// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only, link_name("choose_smaller")]]
global u64 choose_smaller(in u64 a, in u64 b, in u64 first, in u64 last) {
    return a < b ? first : last;
}

[[noinline, runtime_only, link_name("wrap_down")]]
global u32 wrap_down(in u32 value, in u32 restart) {
    return value == 0u32 ? restart : value - 1u32;
}

[[noinline, runtime_only, link_name("adjust_sign")]]
global i32 adjust_sign(in i32 first, in i32 second) {
    i32 difference = first - second;
    if (difference < 0) difference = difference + 2147483647;
    return difference;
}

[[noinline, runtime_only, link_name("conditional_store")]]
global void conditional_store(in u64 tag, in u32 *destination) {
    if (tag != 0u64) *destination = 33u32;
}

union float_storage {
    f32 value;
    u32 bits;
};

[[noinline, runtime_only, link_name("read_raw_word")]]
global u32 read_raw_word(in const f32 *source, in uptr index, in u32 mask) {
    union float_storage word;
    word.value = source[index];
    return word.bits ^ mask;
}

[[noinline, runtime_only, link_name("scale_precisely")]]
global f64 scale_precisely(in f64 value) {
    return value * 0x1.123456789abcdp+0f64;
}

union double_storage {
    f64 value;
    u64 bits;
};

global u32 test_entry() {
    if (choose_smaller(1, 2, 3, 4) != 3 || choose_smaller(2, 2, 3, 4) != 4) return 1;
    if (wrap_down(0, 13) != 13 || wrap_down(1, 13) != 0 ||
        wrap_down(0xffffffffu32, 13) != 0xfffffffeu32) return 2;
    if (adjust_sign(9, 2) != 7 || adjust_sign(2, 9) != 2147483640 ||
        adjust_sign(2, 2) != 0) return 7;
    u32 marker = 13u32;
    conditional_store(0u64, &marker);
    if (marker != 13u32) return 5;
    conditional_store(1u64, &marker);
    if (marker != 33u32) return 6;
    f32 source[2] = {1.25f32, -0.0f32};
    if (read_raw_word(source, 0, 1) != 0x3fa00001u32 ||
        read_raw_word(source, 1, 7) != 0x80000007u32) return 3;
    union double_storage product;
    product.value = scale_precisely(1.0f64);
    if (product.bits != 0x3ff123456789abcdu64) return 4;
    return 0;
}

global u32 test_main() { return test_entry(); }
