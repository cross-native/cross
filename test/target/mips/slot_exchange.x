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

// Borrowing the join's XOR would empty the return slot.
[[noinline, runtime_only]]
global u32 return_slot(const u32 *src, u32 *dst, u32 bias, u32 key) {
    u32 x = *src;
    if (x != 0u32) *dst = (bias + key) << 3u32;
    return x ^ bias;
}

// The shift is needed on just one of two disjoint return paths.
[[noinline, runtime_only]]
global u32 separate_returns(const u32 *src, u32 *dst, u32 bias, u32 key) {
    u32 x = *src;
    if (x != 0u32) {
        *dst = (bias + key) << 3u32;
        return key + x;
    }
    return bias;
}

// The loop header also runs on entry. A mismatch bypasses its bound test.
[[noinline, runtime_only]]
global u32 matching_window(const u32 *left, const u32 *right, u32 start, u32 *seen) {
    u32 i = start;
    bool equal = (bool)1u32;
    while (i < 7u32) {
        u32 pos = i & 3u32;
        equal = left[pos] == right[pos];
        ++i;
        if (!equal) break;
    }
    *seen = (u32)equal;
    return i;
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

struct record { u64 words[24]; };
static struct record records[4] = {
    {{9}}, {{9}}, {{9}},
    {{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}},
};
[[noinline]] static struct record pass(struct record value) { return value; }

// The conversion takes the staging register that holds the last word of the
// copy, so the store of that word must not pass it into the slot.
[[noinline]] static u32 successor(u32 x) { return x + 1u32; }
[[noinline, runtime_only]]
global u32 store_before_conversion(u32 count, u32 other) {
    records[0] = pass(records[3]);
    if (((i32)(f64)count & 7) == 0) other = successor(other);
    return other ^ count;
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
    if (return_slot(src, dst, 3u32, 2u32) != 3u32 || dst[0] != 9u32) return 8u32;
    if (return_slot(src + 1, dst, 3u32, 2u32) != 7u32 || dst[0] != 40u32) return 9u32;
    if (separate_returns(src, dst, 1u32, 2u32) != 1u32 || dst[0] != 40u32) return 10u32;
    if (separate_returns(src + 1, dst, 1u32, 2u32) != 6u32 || dst[0] != 24u32) return 11u32;
    if (matching_window(src, src, 7u32, &observed) != 7u32 || observed != 1u32) return 13u32;
    if (matching_window(src, src, 3u32, &observed) != 7u32 || observed != 1u32) return 14u32;
    if (matching_window(src, dst, 3u32, &observed) != 4u32 || observed != 0u32) return 15u32;
    dst[1] = 1u32;
    if (alias_join(src, dst, 2u32, 2u32, &dst[1]) != 25u32 || dst[1] != 29u32) return 12u32;
    if (reread(src, src, 4u32, 2u32) != 56u32) return 7u32;
    if (store_before_conversion(3u32, 5u32) != 6u32 || records[0].words[23] != 24) return 16u32;
    return 0u32;
}
