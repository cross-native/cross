// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 early_unsigned_values[9];
global i64 early_signed_values[9];
global u32 early_u32_values[10];

// Whole chunks stay within the arrays, whatever the bound; the loop may stop
// before the elements that follow the match. -O3 specializes the calls;
// `used` keeps the bodies the test inspects.
[[noinline, used, link_name("early_exit_less")]]
static uptr early_exit_less(in uptr count, in u64 limit) {
    uptr index = 0;
    while (index < count && early_unsigned_values[index] < limit) {
        index = index + 1;
    }
    return index;
}

[[noinline, used, link_name("early_exit_not_equal")]]
static uptr early_exit_not_equal(in uptr count, in u64 sought) {
    uptr index = 0;
    while (index < count && early_unsigned_values[index] != sought) {
        index = index + 1;
    }
    return index;
}

[[noinline, used, link_name("early_exit_reversed")]]
static uptr early_exit_reversed(in uptr count, in u64 limit) {
    uptr index = 0;
    while (index < count && limit > early_unsigned_values[index]) {
        index = index + 1;
    }
    return index;
}

[[noinline, link_name("early_exit_at_most")]]
static uptr early_exit_at_most(in uptr count, in u64 limit) {
    uptr index = 0;
    while (index < count && early_unsigned_values[index] <= limit) {
        index = index + 1;
    }
    return index;
}

[[noinline, link_name("early_exit_above")]]
static uptr early_exit_above(in uptr count, in u64 floor) {
    uptr index = 0;
    while (index < count && early_unsigned_values[index] > floor) {
        index = index + 1;
    }
    return index;
}

[[noinline, link_name("early_exit_u32")]]
static uptr early_exit_u32(in uptr count, in u32 limit) {
    uptr index = 0;
    while (index < count && early_u32_values[index] <= limit) {
        index = index + 1;
    }
    return index;
}

[[noinline, used, link_name("early_exit_signed")]]
static uptr early_exit_signed(in uptr count, in i64 floor) {
    uptr index = 0;
    while (index < count && early_signed_values[index] >= floor) {
        index = index + 1;
    }
    return index;
}

// Nothing says that the elements after a match exist.
[[noinline, used, link_name("early_exit_pointer")]]
static uptr early_exit_pointer(in const u64 *values, in uptr count,
                               in u64 limit) {
    uptr index = 0;
    while (index < count && values[index] < limit) {
        index = index + 1;
    }
    return index;
}

// The array holds fewer elements than the bound allows.
[[noinline, used, link_name("early_exit_local")]]
static uptr early_exit_local(in uptr count, in u32 first, in u32 sought) {
    u32 values[11];
    for (uptr index = 0; index < 11; ++index) {
        values[index] = first + (u32)index;
    }
    uptr index = 0;
    while (index < count && values[index] != sought) {
        index = index + 1;
    }
    return index;
}

[[noinline, used, link_name("early_exit_volatile")]]
static uptr early_exit_volatile(in volatile u64 *values, in uptr count,
                                in u64 sought) {
    uptr index = 0;
    while (index < count && values[index] != sought) {
        index = index + 1;
    }
    return index;
}

global i32 early_exit_entry() {
    early_unsigned_values[0] = 1;
    early_unsigned_values[1] = 2;
    early_unsigned_values[2] = 3;
    early_unsigned_values[3] = 4;
    early_unsigned_values[4] = 9;
    early_unsigned_values[5] = 12;
    early_unsigned_values[6] = 17;
    early_unsigned_values[7] = 21;
    early_unsigned_values[8] = 30;

    early_signed_values[0] = 7;
    early_signed_values[1] = 5;
    early_signed_values[2] = 3;
    early_signed_values[3] = -1;
    early_signed_values[4] = -4;
    early_signed_values[5] = -8;
    early_signed_values[6] = -9;
    early_signed_values[7] = -12;
    early_signed_values[8] = -15;

    early_u32_values[0] = 1;
    early_u32_values[1] = 2;
    early_u32_values[2] = 3;
    early_u32_values[3] = 4;
    early_u32_values[4] = 5;
    early_u32_values[5] = 6;
    early_u32_values[6] = 7;
    early_u32_values[7] = 8;
    early_u32_values[8] = 9;
    early_u32_values[9] = 10;

    return (early_exit_less(0, 5) == 0) +
           (early_exit_less(3, 5) == 3) +
           (early_exit_less(9, 5) == 4) +
           (early_exit_less(9, 100) == 9) +
           (early_exit_not_equal(9, 1) == 0) +
           (early_exit_not_equal(9, 12) == 5) +
           (early_exit_not_equal(9, 99) == 9) +
           (early_exit_reversed(9, 5) == 4) +
           (early_exit_reversed(3, 5) == 3) +
           (early_exit_at_most(9, 4) == 4) +
           (early_exit_above(9, 2) == 0) +
           (early_exit_u32(10, 6) == 6) +
           (early_exit_signed(9, 0) == 3) +
           (early_exit_signed(2, 0) == 2) +
           (early_exit_signed(9, -20) == 9) +
           (early_exit_volatile(early_unsigned_values, 9, 17) == 6) +
           (early_exit_less(1000, 30) == 8) +
           (early_exit_not_equal(1000, 21) == 7) +
           (early_exit_pointer(early_unsigned_values, 9, 5) == 4) +
           (early_exit_local(1000, 100, 110) == 10) +
           (early_exit_local(9, 100, 110) == 9) +
           (early_exit_local(1000, 100, 103) == 3);
}

// Put one stream in the third argument register. Even with a packed
// path that uses preserved registers, a first hit needs no frame.
[[noinline]]
global uptr early_exit_pair(in uptr unused, in const u8 *a, in const u8 *b) {
    for (uptr i = 0; i < 1024; ++i)
        if (a[i] != b[i]) return i;
    return 1024;
}

[[noinline]]
global uptr early_exit_dynamic(in const u8 *p, in uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] == 0) return i;
    return n;
}
