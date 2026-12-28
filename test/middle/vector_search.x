// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u8 search_bytes[161];
global u8 search_other[161];
global u16 search_halves[161];
global u32 search_words[161];
global u32 small_table[8];
global f32 search_real[161];

[[noinline]] global uptr find_byte(uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (search_bytes[i] == 0) return i;
    return n;
}

// The upper bound inferred from the bits of 49 is 63. Lanes
// between the exact count and that upper bound are not iterations.
[[noinline]] global uptr fixed_prefix() {
    uptr i = 0;
    while (i < 49 && search_halves[i] == 53) ++i;
    return i;
}

[[noinline]] global uptr first_different(uptr n) {
    uptr i = 0;
    while (i < n && search_bytes[i] == search_other[i]) ++i;
    return i;
}

[[noinline]] global uptr digit_prefix(uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u16 c = search_halves[i];
        if (c < 48 || c > 57) return i;
    }
    return n;
}

[[noinline]] global uptr nonnegative_prefix(uptr n) {
    uptr i = 0;
    while (i < n && search_real[i] >= (f32)0) ++i;
    return i;
}

[[noinline]] global u32 prefix_total(uptr n) {
    u32 sum = 7;
    for (uptr i = 0; i < n; ++i) {
        u32 x = search_words[i];
        if (x == 0) break;
        sum += x;
    }
    return sum;
}

[[noinline]] global u32 prefix_count(uptr n) {
    u32 count = 0;
    for (uptr i = 0; i < n; ++i) {
        u32 x = search_words[i];
        if (x == 0) break;
        count += (u32)(x == 3);
    }
    return count;
}

[[noinline]] global u16 first_delimiter(uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u16 c = search_halves[i];
        if (c == 47 || c == 58 || c == 255) return c;
    }
    return 0;
}

[[noinline]] global uptr prefix_copy(u8 *d, uptr n) {
    uptr i = 0;
    while (i < n && search_bytes[i] != 0) {
        d[i] = search_bytes[i];
        ++i;
    }
    return i;
}

// This object can only cover a short search, even though its
// source has no bound check.
[[noinline]] global uptr short_scan() {
    uptr i = 0;
    while (small_table[i] != 0) ++i;
    return i;
}

[[noinline]] global uptr scan_string() {
    uptr i = 0;
    while (search_bytes[i] != 0) ++i;
    return i;
}

[[noinline]] global uptr find_unknown(const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (a[i] == 0) return i;
    return n;
}

[[noinline, fp_exceptions(strict)]] global uptr strict_prefix(uptr n) {
    uptr i = 0;
    while (i < n && search_real[i] >= (f32)0) ++i;
    return i;
}

[[noinline]] global uptr skip_bytes(uptr n, u8 key) {
    const u8 *p = search_bytes;
    while (n && *p == key) {
        ++p;
        --n;
    }
    return n;
}

// Only the first traversal establishes the full extent of both inputs.
[[noinline]] global uptr checked_pair(const u8 *a, const u8 *b, uptr n) {
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) total += a[i] ^ b[i];
    uptr j = 0;
    while (j < n && a[j] == b[j]) ++j;
    return total + j;
}

[[noinline]] global uptr partial_pair(const u8 *a, const u8 *b, uptr n, uptr m) {
    u32 total = 0;
    for (uptr i = 0; i < m; ++i) total += a[i] ^ b[i];
    uptr j = 0;
    while (j < n && a[j] == b[j]) ++j;
    return total + j;
}

[[noinline]] global uptr pointer_zero(const u8 *p) {
    uptr i = 0;
    while (p[i] != 0) ++i;
    return i;
}

[[noinline]] global uptr pointer_mismatch(const u8 *p, const u8 *q, uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] != q[i]) return i;
    return n;
}

[[noinline]] global uptr pointer_until(const u8 *p, const u8 *q, uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (!p[i] || p[i] != q[i]) return i;
    return n;
}

[[noinline]] global uptr pointer_continue(const u8 *p, uptr n) {
    while (n && (*p & 192) == 128) {
        ++p;
        --n;
    }
    return n;
}

[[noinline]] global uptr pointer_copy(u8 *dest, const u8 *p, uptr n) {
    uptr i = 0;
    while (i < n && p[i] != 0) {
        dest[i] = p[i];
        ++i;
    }
    return i;
}

[[noinline]] global u32 pointer_count(const u32 *p, uptr n) {
    u32 count = 7;
    for (uptr i = 0; i < n; ++i) {
        u32 x = p[i];
        if (!x) break;
        count += (u32)(x == 3);
    }
    return count;
}

[[noinline]] global uptr pointer_above(const u64 *p, uptr n, u64 limit) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] > limit) return i;
    return n;
}

[[noinline]] global uptr pointer_below(const i64 *p, uptr n, i64 limit) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] < limit) return i;
    return n;
}

[[noinline]] global uptr volatile_search(const volatile u8 *p, uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] == 0) return i;
    return n;
}

#if $::has_feature($::feature::atomics)
[[noinline]] global uptr atomic_search(u8 [[atomic]] *p, uptr n) {
    for (uptr i = 0; i < n; ++i)
        if (!$::atomic_load(p + i, $::memory::relaxed)) return i;
    return n;
}
#endif

typedef u64 search_u64x2 [[vector_size(16)]];
typedef i64 search_i64x2 [[vector_size(16)]];

[[noinline]] global void compare_pairs(search_i64x2 *results, const search_u64x2 *p,
                                       const search_u64x2 *q) {
    search_u64x2 x = *p, y = *q;
    search_i64x2 a = (search_i64x2)x, b = (search_i64x2)y;
    results[0] = x > y;
    results[1] = a < b;
    results[2] = x == y;
    results[3] = x <= y;
    results[4] = a >= b;
    results[5] = x != y;
}

// The first scalar comparison belongs to both paths. Only a
// positive bound permits it, and a miss must resume at one.
[[noinline]] global i32 signed_limit(const u8 *p, i32 n) {
    for (i32 i = 0; i < n; ++i)
        if (p[i] == 0) return i;
    return n;
}

static i32 check_search() {
    if (signed_limit(0, -1) != -1 || signed_limit(0, 0) != 0) return 190;
    u8 small[4] = {1, 1, 0, 1};
    if (signed_limit(small, 1) != 1 || signed_limit(small, 4) != 2) return 191;
    u8 output[161];
    // A zero immediately before the start must never terminate a scan.
    u8 left[192], right[192];
    for (uptr i = 0; i < 192; ++i) left[i] = right[i] = 128;
    for (uptr k = 1; k <= 32; ++k) {
        left[k - 1] = 0;
        for (uptr hit = 0; hit < 128; ++hit) {
            left[k + hit] = 0;
            if (pointer_zero(left + k) != hit) return 174;
            if (pointer_mismatch(left + k, right + 32 - k, 128) != hit) return 175;
            if (pointer_until(left + k, right, 128) != hit) return 176;
            if (pointer_continue(left + k, 128) != 128 - hit) return 177;
            output[hit] = 73;
            if (pointer_copy(output, left + k, 128) != hit || output[hit] != 73) return 178;
            left[k + hit] = 128;
        }
    }
    u64 large[65];
    for (uptr i = 0; i < 65; ++i) large[i] = 0x7fffffffffffffffu64;
    for (uptr hit = 0; hit < 65; ++hit) {
        large[hit] = 0x8000000000000000u64;
        if (pointer_above(large, 65, 0x7fffffffffffffffu64) != hit) return 179;
        if (pointer_below((const i64 *)large, 65, 0) != hit) return 180;
        large[hit] = 0x7fffffffffffffffu64;
    }
    const u64 limits[6] = {0, 1, 0xffffffffu64, 0x100000000u64,
                           0x8000000000000000u64, 0xffffffffffffffffu64};
    for (uptr x = 0; x < 6; ++x) {
        for (uptr y = 0; y < 6; ++y) {
            search_u64x2 a = limits[x];
            a[1] = limits[5 - x];
            search_u64x2 b = limits[y];
            b[1] = limits[(y + 2) % 6];
            search_i64x2 result[6];
            compare_pairs(result, &a, &b);
            for (uptr i = 0; i < 2; ++i) {
                if (result[0][i] != -(i64)(a[i] > b[i]) ||
                    result[1][i] != -(i64)((i64)a[i] < (i64)b[i]) ||
                    result[2][i] != -(i64)(a[i] == b[i]) ||
                    result[3][i] != -(i64)(a[i] <= b[i]) ||
                    result[4][i] != -(i64)((i64)a[i] >= (i64)b[i]) ||
                    result[5][i] != -(i64)(a[i] != b[i])) return 182;
            }
        }
    }
    for (uptr j = 0; j < 8; ++j) {
        small_table[j] = 0;
        if (short_scan() != j) return 173;
        small_table[j] = 1;
    }
    for (uptr i = 0; i < 161; ++i) {
        search_bytes[i] = search_other[i] = 1;
        search_halves[i] = 53;
        search_real[i] = (f32)i;
        search_words[i] = 3;
    }
    for (uptr hit = 0; hit < 160; ++hit) {
        search_bytes[hit] = 0;
        search_halves[hit] = hit % 3 == 0 ? 47 : hit % 3 == 1 ? 58 : 255;
        search_words[hit] = 0;
        search_real[hit] = hit % 2 ? (f32)-1 : (0.0f32 / 0.0f32);
        // A later match can have an earlier position within its register.
        search_bytes[160] = 0;
        for (uptr n = 0; n <= 161; ++n) {
            uptr length = n < hit ? n : hit;
            if (find_byte(n) != length || first_different(n) != length) return 161;
            if (digit_prefix(n) != length || nonnegative_prefix(n) != length) return 162;
            if (skip_bytes(n, 1) != n - length) return 167;
            if (checked_pair(search_bytes, search_other, n) != length + (n > hit) + (n > 160)) return 168;
            if (partial_pair(search_bytes, search_other, n, hit) != length) return 169;
            if (first_delimiter(n) != (n > hit ? search_halves[hit] : 0)) return 170;
            if (pointer_count(search_words, n) != length + 7) return 181;
            if (prefix_count(n) != length) return 171;
            if (prefix_total(n) != 7 + 3 * length) return 163;
            output[length] = 77;
            if (prefix_copy(output, n) != length || output[length] != 77) return 164;
            if (length && output[length - 1] != 1) return 165;
        }
        if (fixed_prefix() != (hit < 49 ? hit : 49)) return 172;
        if (scan_string() != hit || find_unknown(search_bytes, 16384) != hit) return 166;
        search_bytes[hit] = 1;
        search_halves[hit] = 53;
        search_words[hit] = 3;
        search_real[hit] = (f32)hit;
    }
    return 0;
}
