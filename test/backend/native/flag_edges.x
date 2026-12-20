// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, link_name("order")]]
global i32 order(in i64 x, in i64 y) {
    if (x < y) return 11;
    if (x == y) return 22;
    return 33;
}

[[noinline, link_name("reverse")]]
global i32 reverse(in u64 x, in u64 y) {
    if (x == y) return 11;
    if (y < x) return 22;
    return 33;
}

[[noinline, link_name("offset")]]
global u64 offset(in u64 x, in u64 y, in u64 base) {
    if (x == y) return base;
    u64 above = base + 21u64;
    u64 below = base + 7u64;
    return x < y ? below : above;
}

[[noinline, link_name("scramble")]]
global u64 scramble(in u64 x) { return (x ^ 37u64) * 3u64; }

[[noinline, link_name("across_call")]]
global u64 across_call(in u64 x, in u64 y, in u64 base) {
    if (x == y) return base;
    u64 mixed = scramble(base);
    return x < y ? mixed : 99u64;
}

[[noinline, link_name("merge")]]
global u64 merge(in u64 x, in u64 y, in u64 z) {
    if (z == 9u64) {
        if (x == y) return 17u64;
    }
    if (x < y) return 23u64;
    return 47u64;
}

[[noinline, link_name("zero")]]
global i32 zero(in i64 x) {
    if (x < 0) return 6;
    if (x == 0) return 12;
    return 18;
}

[[noinline, link_name("increment")]]
global u64 increment(in u64 x, in u64 y, in u64 z, in volatile u64 *outp) {
    if (x == y) return 11u64;
    z += 19u64;
    *outp = z;
    return x < y ? z : 37u64;
}

[[noinline, link_name("retreat")]]
global u32 retreat(in u32 x, in u32 y, in u32 z, in volatile u32 *outp) {
    if (x == y) return 3u32;
    z -= 13u32;
    *outp = z;
    return y < x ? z : 37u32;
}

[[noinline, link_name("wrapped")]]
global i32 wrapped(in u32 x, in u32 y) {
    u32 value = x + y;
    if (value == 0u32) return 5;
    if ((i32)value < 0) return 6;
    return 7;
}

[[noinline, link_name("combine_values")]]
global u64 combine_values(in u64 x, in u64 y, in u64 z, in u64 step, in volatile u64 *outp) {
    if (x == y) return 3u64;
    z += step;
    *outp = z;
    return x < y ? z : 37u64;
}

[[noinline, link_name("intervening")]]
global u64 intervening(in u64 x, in u64 y, in u64 z, in u64 t, in volatile u64 *p) {
    if (x == y) return 0;
    *p = (u64)(z < t);
    return x < y ? z : t;
}

[[noinline, link_name("join_equal")]]
global i32 join_equal(in i64 x, in i64 y, in i32 tag) {
    if (tag != 0) {
        if (x < y) return 1;
    } else {
        if (x > y) return 2;
    }
    return x == y ? 3 : 4;
}

[[noinline, link_name("join_different")]]
global i32 join_different(in i64 x, in i64 y, in i32 tag, in i64 z) {
    if (tag != 0) {
        if (x < y) return 1;
    } else {
        if (x > z) return 2;
    }
    return x == y ? 3 : 4;
}

[[noinline, link_name("join_overwrite")]]
global i32 join_overwrite(in i64 x, in i64 y, in i32 tag, in volatile i64 *p) {
    if (tag != 0) {
        if (x < y) return 1;
    } else {
        if (x > y) return 2;
        x = *p;
    }
    return x == y ? 3 : 4;
}

[[noinline, link_name("join_call")]]
global i32 join_call(in u64 x, in u64 y, in i32 tag, in volatile u64 *p) {
    if (tag != 0) {
        if (x < y) return 1;
    } else {
        if (x > y) return 2;
        *p = scramble(y);
    }
    return x == y ? 3 : 4;
}

[[noinline, link_name("loop_exit")]]
global i32 loop_exit(in i64 x, in i64 y, in volatile i64 *p) {
    while (x < y) {
        *p = x;
        x += 1;
    }
    return x == y ? 3 : 4;
}

[[noinline, link_name("loop_header")]]
global i32 loop_header(in i64 x, in i64 y, in volatile i64 *p) {
    if (x < y) return 1;
    do {
        if (x == y) return 3;
        x = *p;
        p += 1;
    } while (x > 0);
    return 4;
}

[[noinline, link_name("join_zero")]]
global i32 join_zero(in i64 x, in i32 tag, in volatile i64 *p) {
    if (tag != 0) {
        x = *p;
        if (x < 0) return 1;
    } else {
        *p = x;
        x = *p;
        if (x < 0) return 2;
    }
    return x == 0 ? 3 : 4;
}

[[noinline, link_name("join_result")]]
global i32 join_result(in u32 x, in u32 y, in i32 tag, in volatile u32 *p) {
    if (tag != 0) {
        x = *p + y;
        *p = x;
    } else {
        *p = x;
        x = *p + y;
    }
    return (i32)x < 0 ? 3 : 4;
}

global u32 test_entry() {
    volatile u64 wide = 0u64;
    volatile u32 narrow = 0u32;
    if (order(-7, 4) != 11 || order(4, 4) != 22 || order(4, -7) != 33) return 1;
    if (reverse(0, 0) != 11 || reverse(0xffffffffffffffffu64, 4) != 22 ||
        reverse(4, 0xffffffffffffffffu64) != 33) return 2;
    if (offset(2, 3, 4) != 11 || offset(3, 2, 4) != 25 || offset(3, 3, 4) != 4) return 3;
    if (across_call(4, 5, 1) != 108 || across_call(5, 4, 1) != 99 ||
        across_call(4, 4, 1) != 1) return 4;
    if (merge(2, 2, 9) != 17 || merge(2, 3, 9) != 23 || merge(3, 2, 9) != 47 ||
        merge(2, 3, 10) != 23 || merge(3, 2, 8) != 47 || merge(2, 2, 8) != 47) return 5;
    if (zero(-1) != 6 || zero(0) != 12 || zero(9) != 18) return 6;
    if (increment(1, 1, 5, &wide) != 11 || wide != 0) return 7;
    if (increment(1, 3, 5, &wide) != 24 || wide != 24) return 8;
    if (increment(3, 1, 0xffffffffffffffffu64, &wide) != 37 || wide != 18) return 9;
    if (retreat(3, 1, 12, &narrow) != 0xffffffffu32 || narrow != 0xffffffffu32) return 10;
    if (retreat(1, 3, 19, &narrow) != 37 || narrow != 6) return 11;
    if (wrapped(0x7fffffffu32, 1) != 6 || wrapped(0xffffffffu32, 1) != 5 ||
        wrapped(0x80000000u32, 0x80000003u32) != 7) return 12;
    if (combine_values(1, 2, 5, 7, &wide) != 12 || wide != 12) return 13;
    if (combine_values(2, 1, 0xffffffffffffffffu64, 2, &wide) != 37 || wide != 1) return 14;
    if (intervening(1, 2, 9, 3, &wide) != 9 || wide != 0) return 15;
    if (intervening(2, 1, 3, 9, &wide) != 9 || wide != 1) return 16;
    if (join_equal(2, 3, 1) != 1 || join_equal(3, 2, 0) != 2 ||
        join_equal(3, 3, 1) != 3 || join_equal(3, 3, 0) != 3 ||
        join_equal(3, 2, 1) != 4 || join_equal(2, 3, 0) != 4) return 17;
    if (join_different(2, 3, 0, 2) != 4 || join_different(2, 2, 0, 3) != 3 ||
        join_different(3, 3, 1, 2) != 3) return 18;
    volatile i64 values[2] = {5, 0};
    if (join_overwrite(2, 5, 0, values) != 3 || join_overwrite(2, 2, 0, values) != 4 ||
        join_overwrite(5, 3, 1, values) != 4) return 19;
    if (loop_header(9, 5, values) != 3 || loop_header(9, 6, values) != 4) return 20;
    if (loop_exit(6, 5, values) != 4 || loop_exit(2, 5, values) != 3 ||
        values[0] != 4) return 21;
    if (join_zero(0, 1, values) != 4 || join_zero(0, 0, values) != 3 ||
        join_zero(-1, 0, values) != 2 || join_zero(0, 1, values) != 1) return 22;
    // ADD sets both OF and SF on signed overflow. Only SF describes the sign.
    narrow = 0x7fffffffu32;
    if (join_result(0, 1, 1, &narrow) != 3 || narrow != 0x80000000u32 ||
        join_result(0xffffffffu32, 1, 0, &narrow) != 4 ||
        join_result(0x7fffffffu32, 1, 0, &narrow) != 3) return 23;
    if (join_call(5, 5, 0, &wide) != 3 || wide != 96 ||
        join_call(5, 3, 1, &wide) != 4) return 24;
    return 0;
}

global u32 test_main() { return test_entry(); }
