// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Start the index in the fourth Microsoft or sixth SysV argument.
// This exposes the missed tie even when the ABI precolors arguments.
#ifdef TEST_WIN64
#define COMBINE_ARGS(p, i, n, a, b, c, d, e, f) a, b, p, i, n, c, d, e, f
#else
#define COMBINE_ARGS(p, i, n, a, b, c, d, e, f) p, a, b, c, d, i, n, e, f
#endif

[[noinline]] global u32 combine(COMBINE_ARGS(u32 *data, u32 index, u32 n,
                                           u32 a, u32 b, u32 c, u32 d, u32 e, u32 f)) {
    while (n--) {
        if (index >= n) break;
        index = data[index & 23];
        a += n ^ 1;
        b += n ^ 2;
        c += n ^ 3;
        d += n ^ 4;
        e += n ^ 5;
        f += n ^ 6;
    }
    return (index + 1) ^ a ^ b ^ c ^ d ^ e ^ f;
}

[[noinline]] global u32 retain(u32 *data, u32 index, u32 n) {
    u32 total = 0;
    while (n--) {
        u32 next = data[index & 23];
        if (next < n) total += index;
        index = next;
    }
    return total;
}

[[noinline]] global u32 separate(u8 *a, u32 n, u32 limit) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) {
        if (!a[i]) continue;
        u32 j = 0;
        while (j < limit && a[j] != a[i]) ++j;
        total += j;
    }
    return total;
}

[[noinline]] global u32 skip_small(u8 *a, u32 n, u32 limit) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 j = 0;
        if (a[i] < 5) continue;
        while (j < limit && a[j] != a[i]) ++j;
        total += j;
    }
    return total;
}

[[noinline]] global u32 take_large(u8 *a, u32 n, u32 limit) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 j = 0;
        if (a[i] >= 5) {
            while (j < limit && a[j] != a[i]) ++j;
            total += j;
        }
    }
    return total;
}

[[noinline]] global u32 paired(u8 *a, u32 n, u32 limit) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 k = i, j = 0;
        if (a[i] < 5) continue;
        while (j < limit && a[j] != a[i]) {
            k ^= a[j];
            ++j;
        }
        total += k + j;
    }
    return total;
}

[[noinline]] global u32 shared(u8 *a, u32 n, u32 limit) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 j = 0;
        if (a[i] < 5) {
            while (j < limit && a[j] == a[i]) ++j;
            total += j;
            continue;
        }
        while (j < limit && a[j] != a[i]) ++j;
        total += j;
    }
    return total;
}

[[abi("sysv_abi")]] global i32 check_edges() {
    u32 table[24] = {9, 3, 20, 23, 2, 0, 6, 5, 15, 8, 21, 7,
                     19, 12, 11, 13, 1, 14, 18, 10, 16, 17, 22, 4};
    if (combine(COMBINE_ARGS(table, 9, 57, 1, 3, 5, 7, 11, 13)) != 27) return 1;
    if (combine(COMBINE_ARGS(table, 4, 0, 1, 3, 5, 7, 11, 13)) != 3) return 2;
    if (combine(COMBINE_ARGS(table, 27, 62, 1, 3, 5, 7, 11, 13)) != 23) return 3;
    if (retain(table, 27, 62) != 570) return 4;
    if (retain(table, 0xffffffffu32, 49) != 400) return 5;
    u8 values[12] = {9, 0, 2, 6, 2, 0, 7, 4, 18, 8, 9, 7};
    if (separate(values, 12, 12) != 43) return 6;
    if (separate(values, 12, 3) != 22) return 6;
    if (separate(values, 12, 0) != 0) return 6;
    if (skip_small(values, 12, 12) != 32) return 7;
    if (skip_small(values, 12, 3) != 15) return 7;
    if (skip_small(values, 12, 0) != 0) return 7;
    if (take_large(values, 12, 12) != 32) return 8;
    if (take_large(values, 12, 3) != 15) return 8;
    if (take_large(values, 12, 0) != 0) return 8;
    if (paired(values, 12, 12) != 90) return 9;
    if (paired(values, 12, 3) != 51) return 9;
    if (paired(values, 12, 0) != 47) return 9;
    if (shared(values + 1, 11, 11) != 38) return 10;
    if (shared(values + 1, 11, 3) != 19) return 10;
    if (shared(values + 1, 11, 0) != 0) return 10;
    return 0;
}
