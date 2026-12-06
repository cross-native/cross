// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Restore Status unchanged on either arm. The following read must see
// the caller's value through the taken edge as well as the fallthrough.
[[noinline, runtime_only]]
global u32 status_roundtrip(in u32 choice) {
    u32 first, second;
    $::_mfc0(first, 12);
    if (choice) $::_mtc0(first, 12);
    $::_mfc0(second, 12);
    return first ^ second;
}

[[noinline, runtime_only]]
global u32 choose_products(in const u32 *p, in u32 x, in u32 mode) {
    u32 first = p[0] * x;
    if (mode & 1u32) first = first / p[1];
    if (mode & 2u32) return first * p[2] + x;
    return first ^ p[2];
}

[[noinline, runtime_only]]
global f32 compare_products(in f32 x, in f32 y, in f32 gate) {
    f32 left = x * x;
    f32 right = y * y;
    if (left > gate) return left - right;
    if (right > gate) return right + left;
    return left;
}

[[noinline, runtime_only]]
global f32 guarded_quotient(in i32 take, in f32 x, in f32 y) {
    if (take) return x / y;
    return x + 8.0f32;
}

global i32 test_entry() {
    u32 p[3] = {19, 5, 7};
    if (status_roundtrip(0u32) != 0u32 || status_roundtrip(1u32) != 0u32) return 1;
    if (choose_products(p, 7u32, 0u32) != (133u32 ^ 7u32) ||
        choose_products(p, 7u32, 1u32) != (26u32 ^ 7u32) ||
        choose_products(p, 7u32, 2u32) != 938u32 ||
        choose_products(p, 7u32, 3u32) != 189u32) return 2;
    if (compare_products(3.0f32, 4.0f32, 8.0f32) != -7.0f32 ||
        compare_products(3.0f32, 4.0f32, 9.0f32) != 25.0f32 ||
        compare_products(3.0f32, 4.0f32, 16.0f32) != 9.0f32) return 3;
#ifdef CHECK_TRAP
    u32 saved;
    $::_cfc1(saved, 31);
    u32 trapping = saved | (1u32 << 11);
    $::_ctc1(trapping, 31);
    if (guarded_quotient(0, 0.0f32, 0.0f32) != 8.0f32 ||
        guarded_quotient(1, 6.0f32, 2.0f32) != 3.0f32) return 4;
#ifdef TAKE_INVALID
    if (guarded_quotient(1, 0.0f32, 0.0f32) == 0.0f32) return 5;
#endif
    $::_ctc1(saved, 31);
#endif
    return 0;
}
