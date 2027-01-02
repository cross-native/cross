// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 add_over(u32 a, u32 b, u32 *result) {
    *result = a + b;
    return *result < a;
}

[[noinline, runtime_only]]
global u32 sub_under(u32 a, u32 b, u32 *result) {
    *result = a - b;
    return a < b;
}

[[noinline, runtime_only]]
global u32 add_five(u32 a, u32 *result) {
    *result = a + 5;
    return *result < a;
}

[[noinline, runtime_only]]
global u32 sub_five(u32 a, u32 *result) {
    *result = a - 5;
    return a < 5;
}

// Thumb-2 can encode this as ADDW, which has no flag output.
[[noinline, runtime_only]]
global u32 add_wide(u32 a, u32 *result) {
    *result = a + 4093;
    return *result < a;
}

[[noinline, runtime_only]]
global u32 add_clamp(u32 a, u32 b) {
    const u32 s = a + b;
    return s >= b ? s : 0xffffffff;
}

[[noinline, runtime_only]]
global void branch_over(u32 a, u32 b, u32 *result) {
    const u32 s = a + b;
    if (s < a) *result = 1;
    else *result = s;
}

// HI also reads Z, and signed order depends on N and V.
[[noinline, runtime_only]]
global u32 higher_sum(u32 a, u32 b, u32 *result) {
    *result = a + b;
    return *result > a;
}

[[noinline, runtime_only]]
global u32 signed_less(u32 a, u32 b, u32 *result) {
    *result = a + b;
    return (i32)*result < (i32)a;
}

// On Thumb-1 the increment also writes C.
[[noinline, runtime_only]]
global u32 two_sums(u32 a, u32 b, u32 *result) {
    const u32 s = a + b;
    result[0] = s;
    result[1] = b + 1;
    return s < a;
}

[[noinline, runtime_only]]
global u32 add_three(const u32 *a, const u32 *b, u32 *result) {
    u32 c = 0;
    for (u32 i = 0; i < 3; ++i) {
        const u32 s = a[i] + b[i], t = s + c;
        c = (u32)(s < a[i]) | (u32)(t < s);
        result[i] = t;
    }
    return c;
}

global i32 test_main() {
    const u32 max = 0xffffffff;
    u32 s;
    if (!add_over(max, 1, &s) || s != 0 || add_over(4, 5, &s) || s != 9) return 1;
    if (!sub_under(0, 1, &s) || s != max || sub_under(4, 4, &s) || s != 0) return 2;
    if (!add_five(max - 4, &s) || s != 0 || add_five(max - 5, &s) || s != max) return 3;
    if (add_clamp(3, 4) != 7 || add_clamp(5, max) != max) return 4;
    branch_over(max, 3, &s);
    if (s != 1) return 5;
    branch_over(5, 3, &s);
    if (s != 8) return 6;
    if (higher_sum(7, 0, &s) || !higher_sum(7, 1, &s) || higher_sum(max, 1, &s)) return 7;
    if (!signed_less(0x7fffffff, 1, &s) || signed_less(max, 1, &s)) return 8;
    const u32 a[3] = {max, max, max}, b[3] = {1, 0, 3};
    u32 result[3];
    if (!add_three(a, b, result) || result[0] || result[1] || result[2] != 3) return 9;
    if (!sub_five(4, &s) || s != max || sub_five(5, &s) || s) return 10;
    if (!add_wide(max, &s) || s != 4092 || add_wide(2, &s) || s != 4095) return 11;
    if (!two_sums(max, 1, result) || result[0] || result[1] != 2) return 12;
    if (two_sums(0, max, result) || result[0] != max || result[1]) return 13;
    return 0;
}

global i32 test_entry() { return test_main(); }
