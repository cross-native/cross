// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 sum_samples(const u32 *src, u32 *dst, u32 n, u32 bias, u32 *total) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 x = src[i];
        if (x != 0u32) dst[i] = (bias + i) << 3u32;
        sum += x;
        *total = sum;
    }
    return sum + dst[0];
}

[[noinline, runtime_only]]
global u32 mark_equal(const u32 *src, u32 *dst, u32 n, u32 key, u32 *mark) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 x = src[i];
        bool equal = x == key;
        if (equal) dst[i] = (key + i) << 3u32;
        sum += x;
        *mark = (u32)equal;
    }
    return sum + dst[0];
}

// The join uses the value defined on the nonzero arm.
[[noinline, runtime_only]]
global u32 adjusted_sum(const u32 *src, u32 n, u32 bias) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 x = src[i];
        if (x != 0u32) x += bias + i;
        sum += x;
    }
    return sum;
}

// The selected slot writes the physical register the branch tests.
[[noinline, runtime_only]]
global u32 reread(const u32 *src, u32 *dst, u32 n, u32 bias) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        if (src[i] != 0u32) dst[i] = (bias + i) << 3u32;
        sum += dst[i];
    }
    return sum;
}

// The only arithmetic in the join is already bound to its exit.
[[noinline, runtime_only]]
global u32 reserved(const u32 *src, u32 *dst, u32 n, u32 bias) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 x = src[i];
        if (x != 0u32) dst[i] = (bias + i) << 3u32;
        sum += x;
    }
    return sum + bias + dst[0];
}

// The join load can observe a store on the longer arm.
[[noinline, runtime_only]]
global u32 alias_join(const u32 *src, u32 *dst, u32 n, u32 bias, u32 *last) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 x = src[i];
        if (x != 0u32) dst[i] = (bias + i) << 3u32;
        sum += *last;
        *last = sum + x;
    }
    return sum;
}

global u32 test_entry() {
    u32 src[4] = {0u32, 4u32, 2u32, 0u32};
    u32 dst[4] = {9u32, 8u32, 7u32, 6u32};
    u32 observed = 99u32;
    if (sum_samples(src, dst, 4u32, 3u32, &observed) != 15u32 || observed != 6u32) return 1u32;
    if (dst[0] != 9u32 || dst[1] != 32u32 || dst[2] != 40u32 || dst[3] != 6u32) return 2u32;
    if (mark_equal(src, dst, 3u32, 2u32, &observed) != 15u32 || observed != 1u32) return 3u32;
    if (mark_equal(src, dst, 4u32, 2u32, &observed) != 15u32 || observed != 0u32) return 4u32;
    if (dst[1] != 32u32 || dst[2] != 32u32) return 5u32;
    if (adjusted_sum(src, 4u32, 3u32) != 15u32) return 6u32;
    if (reserved(src, dst, 4u32, 3u32) != 18u32) return 8u32;
    dst[1] = 1u32;
    if (alias_join(src, dst, 2u32, 2u32, &dst[1]) != 25u32 || dst[1] != 29u32) return 9u32;
    if (reread(src, src, 4u32, 2u32) != 56u32) return 7u32;
    return 0u32;
}
