// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile i32 reading;

[[noinline, weak]] global i32 sample_meter(i32 a) {
    return a + reading;
}

// A non-leaf private target used only in tail position by a fixed entry.
[[noinline]] static i32 settle_meter(i32 a, i32 b) {
    return sample_meter(a) + b * 3;
}

[[noinline]] global i32 select_meter(i32 a, i32 mode) {
    if (mode == 1) return settle_meter(a, 8);
    if (mode == 2) return settle_meter(a + 5, 1);
    return 12;
}

// The target returns its first input in the result register on one path.
// The forwarding functions have different argument orders and live inputs.
[[noinline]] static i32 late_value(i32 a, i32 b) {
    if (b == 0) return a;
    return sample_meter(b) - a;
}

[[noinline]] static i32 cold_route(i32 selector, i32 n) {
    if (selector == 0) return n + 21;
    return late_value(n, selector);
}

[[noinline]] static i32 hot_route(i32 n, i32 delta, i32 spare) {
    return late_value(delta, n + spare);
}

[[noinline]] global i32 route_sum(i32 n, i32 rounds) {
    i32 result = 0;
    for (i32 i = 0; i < rounds; ++i) {
        result += hot_route(n, i + 10, 2);
        result += cold_route(i == rounds - 1 ? 5 : 0, n);
    }
    return result;
}

[[noinline]] global i32 decode_row(i32 a, i32 b, i32 c, i32 d, i32 e,
                                   i32 f, i32 g, i32 h, i32 i, i32 j) {
    return a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h + 9*i + 10*j;
}

[[noinline]] global i32 reverse_row(i32 a, i32 b, i32 c, i32 d, i32 e,
                                    i32 f, i32 g, i32 h, i32 i, i32 j) {
    i32 bump = sample_meter(a);
    return decode_row(j, i, h, g, f, e, d, c, b, bump);
}

// A short incoming area cannot carry decode_row's stack arguments.
[[noinline]] global i32 extend_row(i32 a) {
    return decode_row(1, 2, 3, 4, 5, 6, 7, 8, 9, a);
}

[[noinline]] static i32 deep_count(i32 bound, i32 weight) {
    if (bound == 0) return weight;
    i32 here = sample_meter(weight);
    return deep_count(bound - 1, weight + 2) + here;
}

[[noinline]] static i32 count_even(i32 bound, i32 weight);
[[noinline]] static i32 count_odd(i32 bound, i32 weight) {
    if (bound == 0) return weight - 1;
    return count_even(bound - 1, weight + 2) - 3;
}

[[noinline]] static i32 count_even(i32 bound, i32 weight) {
    if (bound == 0) return weight + 1;
    i32 here = sample_meter(weight);
    return count_odd(bound - 1, weight - 4) + here;
}

[[noinline]] static i32 address_route(i32 a, i32 b) {
    return late_value(b, a);
}

global i32 (*volatile dispatch_meter)(i32, i32) = address_route;

[[noinline]] static i32 add_digits(i32 tens, i32 ones) {
    return tens * 10 + ones;
}

// The retained caller uses the base interface. The private leaf can also
// define the upper bits of the result register.
[[noinline, used]] static i32 keep_interface(i32 ones, i32 tens) {
    return add_digits(tens, ones);
}

global i32 test_entry() {
    reading = 13;
    if (select_meter(4, 0) != 12 || select_meter(4, 1) != 41 ||
        select_meter(4, 2) != 25) return 1;
    if (route_sum(7, 4) != 137) return 2;
    if (reverse_row(1, 2, 3, 4, 5, 6, 7, 8, 9, 10) != 350) return 3;
    if (extend_row(13) != 415) return 4;
    if (deep_count(4, 5) != 97) return 5;
    if (count_even(3, 20) != 74 || count_odd(3, 20) != 50) return 6;
    if (dispatch_meter != address_route || dispatch_meter(5, 7) != 11 ||
        address_route(0, 9) != 9) return 7;
    if (keep_interface(-50, -4) != -90) return 8;
    return 0;
}

global i32 test_main() { return test_entry(); }
