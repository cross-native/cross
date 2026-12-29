// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 first_cell = 7;
static i32 second_cell = 19;
static const i32 *saved_address;

[[noinline]] global f64 choose_weight(u32 n) {
    const f64 weights[4] = {-0.135, 0.375, -0.627, 0.875};
    return weights[n & 3];
}

[[noinline]] global i32 choose_reference(u32 n) {
    i32 *references[4] = {&first_cell, &second_cell, &first_cell, &second_cell};
    return *references[n & 3];
}

typedef i32 (*unary_function)(i32 x);
[[noinline]] static i32 add_six(i32 x) { return x + 6; }
[[noinline]] static i32 triple_value(i32 x) { return x * 3; }

[[noinline]] global i32 choose_function(u32 n, i32 value) {
    unary_function functions[4] = {add_six, triple_value, add_six, triple_value};
    return functions[n & 3](value);
}

[[noinline]] global i32 constant_index() {
    const i32 choices[4] = {7, 17, 29, 41};
    return choices[1] + choices[3];
}

[[noinline]] global i32 written_element(u32 n, i32 new_value) {
    i32 values[4] = {7, 17, 29, 41};
    values[2] = new_value;
    return values[n & 3];
}

[[noinline]] global i32 volatile_element(u32 n) {
    volatile i32 values[4] = {7, 17, 29, 41};
    return values[n & 3];
}

[[noinline]] static void save_address(const i32 *p) {
    saved_address = p;
}

[[noinline]] global i32 escaped_address(u32 n) {
    const i32 values[4] = {7, 17, 29, 41};
    save_address(&values[0]);
    const i32 value = saved_address[n & 3];
    saved_address = 0;
    return value;
}

[[noinline]] global u32 compared_address(u32 depth, const i32 *outer) {
    const i32 values[4] = {7, 17, 29, 41};
    if (depth == 0) return &values[0] != outer;
    return compared_address(depth - 1, &values[0]);
}

[[noinline]] global i32 recursive_table(u32 depth, u32 n) {
    const i32 choices[4] = {7, 17, 29, 41};
    if (depth == 0) return choices[n & 3];
    return recursive_table(depth - 1, n + 1) + choices[n & 3];
}

[[noinline]] global i32 big_table(u32 n) {
    const i32 picks[16] = {
        1, 31, 2, 37, 3, 41, 5, 43, 7, 47, 11, 53, 13, 59, 17, 61
    };
    return picks[n & 15];
}

[[noinline]] static u32 replace_word(u32 *p, u32 n, u32 value) {
    const u32 old = p[n];
    p[n] = value;
    return old;
}

[[noinline]] global u32 mutable_table(u32 n, u32 value) {
    u32 words[32] = {
        101001, 202002, 303003, 404004, 505005, 606006, 707007, 808008,
        109001, 209002, 309003, 409004, 509005, 609006, 709007, 809008,
        111001, 222002, 333003, 444004, 555005, 666006, 777007, 888008,
        119001, 229002, 339003, 449004, 559005, 669006, 779007, 889008
    };
    const u32 before = replace_word(&words[0], n, value);
    return before + words[n];
}

global i32 test_entry() {
    if (choose_weight(2) != -0.627 || choose_weight(3) != 0.875) return 1;
    if (choose_reference(1) != 19 || choose_reference(2) != 7) return 2;
    if (choose_function(1, 5) != 15 || choose_function(2, 9) != 15) return 3;
    if (constant_index() != 58) return 4;
    if (written_element(2, 53) != 53 || volatile_element(2) != 29) return 5;
    if (escaped_address(3) != 41 || compared_address(2, 0) != 1) return 6;
    if (recursive_table(3, 1) != 94) return 7;
    if (big_table(13) != 59) return 8;
    if (mutable_table(1, 5) != 202007 || mutable_table(1, 8) != 202010 ||
        mutable_table(30, 3) != 779010 || mutable_table(31, 2) != 889010) return 9;
    return 0;
}

global i32 test_main() { return test_entry(); }
