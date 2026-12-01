// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 lookup[64] = {1u32, 2u32, 3u32, 4u32};
global u32 cells[4] = {1u32, 2u32, 3u32, 4u32};
global volatile u32 bounds_trace;
global volatile u32 expected_trace;

[[noinline]] global u32 proved_range(in u32 i) {
    return cells[i & 3u32];
}

[[noinline]] global u32 proved_signed_guard(in i32 i) {
    if (i < 0i32 || i >= 4i32) return 0u32;
    return cells[i];
}

[[noinline]] global u32 proved_vla_guard(in u32 n, in u32 i) {
    u32 a[n];
    if (i >= n) return 0u32;
    a[i] = 7u32;
    return a[i];
}

[[noinline]] global u32 dominated(in u32 i) {
    return cells[i] + (u32)(&cells[i] == &cells[0]);
}

[[noinline]] global u32 proved_descending() {
    u32 sum = 0u32;
    for (i32 i = 3i32; i >= 0i32; --i) sum += cells[i];
    return sum;
}

[[noinline]] global u32 proved_limit(in u32 n) {
    if (n > 64u32) return 0u32;
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += lookup[i];
    return sum;
}

[[noinline]] global u32 version_sum(in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += lookup[i];
    return sum;
}

[[noinline]] global u32 forward(in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        bounds_trace = 10u32 * bounds_trace + 1u32;
        sum += cells[i];
        bounds_trace = 10u32 * bounds_trace + 2u32;
    }
    return sum;
}

[[noinline]] global u32 backward(in i32 first, in i32 last) {
    u32 sum = 0u32;
    for (i32 i = first; i >= last; --i) {
        bounds_trace = 10u32 * bounds_trace + 1u32;
        sum += cells[i];
        bounds_trace = 10u32 * bounds_trace + 2u32;
    }
    return sum;
}

[[noinline]] global u32 strided(in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; i += 2u32) {
        bounds_trace = 10u32 * bounds_trace + 1u32;
        sum += cells[i];
        bounds_trace = 10u32 * bounds_trace + 2u32;
    }
    return sum;
}

[[noinline]] global u32 wrapping(in u32 last) {
    u32 sum = 0u32;
    for (u32 i = 1u32; i >= last; i -= 3u32) {
        bounds_trace = 10u32 * bounds_trace + 1u32;
        sum += cells[i];
        bounds_trace = 10u32 * bounds_trace + 2u32;
    }
    return sum;
}

[[noinline]] global u32 nested(in u32 n) {
    u32 sum = 0u32;
    for (u32 row = 0u32; row < 2u32; ++row) {
        bounds_trace = 10u32 * bounds_trace + 3u32;
        for (u32 col = 0u32; col < n; ++col) {
            bounds_trace = 10u32 * bounds_trace + 1u32;
            sum += cells[col];
            bounds_trace = 10u32 * bounds_trace + 2u32;
        }
    }
    return sum;
}

[[noinline]] global u32 early(in u32 n, in u32 stop) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        bounds_trace = 10u32 * bounds_trace + 1u32;
        if (i == stop) break;
        sum += cells[i];
        bounds_trace = 10u32 * bounds_trace + 2u32;
    }
    return sum;
}

global u32 loops_ok() {
    if (version_sum(0u32) != 0u32 || version_sum(64u32) != 10u32 ||
        proved_limit(64u32) != 10u32 || proved_limit(65u32) != 0u32) return 1u32;
    if (proved_range(7u32) != 4u32 || proved_signed_guard(-1i32) != 0u32 ||
        proved_signed_guard(1i32) != 2u32 || proved_vla_guard(5u32, 4u32) != 7u32 ||
        dominated(1u32) != 2u32 || proved_descending() != 10u32) return 2u32;
    if (forward(4u32) != 10u32 || bounds_trace != 12121212u32) return 3u32;
    bounds_trace = 0u32;
    if (backward(3i32, 0i32) != 10u32 || bounds_trace != 12121212u32) return 4u32;
    bounds_trace = 0u32;
    if (strided(4u32) != 4u32 || bounds_trace != 1212u32) return 5u32;
    bounds_trace = 0u32;
    if (nested(1u32) != 2u32 || bounds_trace != 312312u32) return 6u32;
    bounds_trace = 0u32;
    if (early(10u32, 2u32) != 3u32 || bounds_trace != 12121u32) return 7u32;
    bounds_trace = 0u32;
    if (early(4u32, 2u32) != 3u32 || bounds_trace != 12121u32) return 8u32;
    return 0u32;
}

global u32 loops_forward() { expected_trace = 121212121u32; return forward(5u32); }
global u32 loops_backward() { expected_trace = 12121u32; return backward(1i32, -1i32); }
global u32 loops_strided() { expected_trace = 12121u32; return strided(5u32); }
global u32 loops_wrapping() { expected_trace = 121u32; return wrapping(1u32); }
global u32 loops_nested() { expected_trace = 3121212121u32; return nested(5u32); }
global u32 loops_early() { expected_trace = 121212121u32; return early(6u32, 5u32); }

#if defined(CASE)
global u32 test_entry() { return CASE(); }
#endif
