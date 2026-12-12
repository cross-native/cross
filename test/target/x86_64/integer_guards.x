// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, link_name("reflect")]]
global u32 reflect(in u32 x) {
    return 47u32 - (x & 13u32);
}

[[noinline, link_name("borrow")]]
global u32 borrow(in u32 x) {
    return 41u32 - (x & 13u32);
}

[[noinline, link_name("reflect_wide")]]
global u64 reflect_wide(in u64 x) {
    return 63u64 - (x & 63u64);
}

[[noinline, link_name("find_stop")]]
global u32 find_stop(in const u32 *values, in u32 stop) {
    u32 i = 0;
    while (values[i] != 0u32 && values[i] != stop) ++i;
    return i;
}

[[noinline, link_name("bounds")]]
global u32 bounds(in u32 x, in u32 low, in u32 high, in u32 y) {
    if (x < low || y > high) {
        low += 2u32;
        x = y;
        high = 127u32;
    }
    return low + (high ^ x);
}

[[noinline, link_name("scatter")]]
global u32 scatter(in u8 *dest, in const u8 *input) {
    u32 cursor = 0;
    for (u32 i = 0; i < 40u32; i += 2u32) {
        u32 x = input[i];
        if (x > 150u32) {
            if (x == 255u32) return cursor;
            dest[cursor] = (u8)x;
            dest[cursor + 1u32] = 32u8;
            cursor += 2u32;
        } else {
            dest[cursor] = (u8)x;
            dest[cursor + 1u32] = input[i + 1u32];
            dest[cursor + 2u32] = 33u8;
            cursor += 3u32;
        }
    }
    return cursor;
}

[[noinline, link_name("wrap_index")]]
global u32 wrap_index(in u8 *dest, in const u8 *input) {
    u32 cursor = 0xffffffffu32;
    for (u32 i = 0; i < 40u32; i += 2u32) {
        if (input[i] > 150u32) {
            if (input[i] == 255u32) return cursor;
            dest[cursor + 1u32] = input[i];
            cursor += 2u32;
        } else {
            dest[cursor + 1u32] = input[i + 1u32];
            cursor += 3u32;
        }
    }
    return cursor;
}

[[noinline, link_name("pairs")]]
global u64 pairs(in const u64 *a, in const u64 *indices, in uptr n, in uptr turns) {
    u64 total = 0u64;
    for (uptr j = 0; j < turns; ++j) {
        for (uptr i = 0; i < n; ++i) {
            uptr p = indices[i] & 7uptr;
            total += (a[p] ^ a[(p + 3uptr) & 7uptr]) + j;
        }
    }
    return total;
}

[[noinline, link_name("classify")]]
global u32 classify(in const u8 *data, in u32 n) {
    u32 total = 0;
    u32 i = 0;
    while (i < n) {
        u32 code = data[i];
        ++i;
        if ((code & 64u32) != 0u32) {
            if (code >= 80u32 && code < 95u32) {
                code &= 7u32;
                ++i;
            } else {
                code = code / 3u32;
            }
        }
        total = (total * 3u32) ^ code;
    }
    return total;
}

[[noinline, link_name("prefixes")]]
global u32 prefixes(in const u8 *values, in u32 running, in u32 total) {
    for (u32 i = 0; i < 64u32; ++i) {
        running += values[i];
        total += running;
    }
    return running ^ total;
}

[[noinline, link_name("prefixes_wide")]]
global u64 prefixes_wide(in const u8 *values, in u64 running, in u64 total) {
    for (u32 i = 0; i < 64u32; ++i) {
        running += values[i];
        total += running;
    }
    return running ^ total;
}

[[noinline, link_name("visible")]]
global u32 visible(in const u8 *values, in u32 *output, in u32 running, in u32 total) {
    for (u32 i = 0; i < 64u32; ++i) {
        running += values[i];
        output[i] = running;
        total += running;
    }
    return running ^ total;
}

[[noinline, link_name("backward")]]
global u32 backward(in const u8 *values, in u32 base, in u32 threshold) {
    u32 best = 0;
    for (u32 i = 3u32; i < 35u32; ++i) {
        u32 index = base - i;
        u32 value = values[index & 63u32];
        if (value < threshold) continue;
        if (value == 255u32) return i;
        best = i;
        threshold = value + 1u32;
    }
    return best;
}

[[abi("sysv_abi")]]
global i32 test_entry() {
    for (u32 i = 0; i < 128u32; ++i) {
        if (reflect(i) + (i & 13u32) != 47u32) return 1;
        if (borrow(i) + (i & 13u32) != 41u32) return 2;
        if (reflect_wide(i) + (i & 63u32) != 63u64) return 3;
    }
    u32 values[5] = {9u32, 4u32, 8u32, 0u32, 6u32};
    if (find_stop(values, 9u32) != 0u32 || find_stop(values, 8u32) != 2u32 ||
        find_stop(values, 6u32) != 3u32) return 4;
    if (bounds(4u32, 3u32, 9u32, 8u32) != 16u32 ||
        bounds(2u32, 3u32, 9u32, 8u32) != 124u32 ||
        bounds(4u32, 3u32, 9u32, 10u32) != 122u32 ||
        bounds(2u32, 3u32, 9u32, 10u32) != 122u32) return 5;
    u8 input[40];
    u8 output[61];
    for (u32 i = 0; i < 40u32; i += 4u32) {
        input[i] = 177u8;
        input[i + 1u32] = 4u8;
        input[i + 2u32] = (u8)i;
        input[i + 3u32] = 19u8;
    }
    output[50] = 99u8;
    if (scatter(output, input) != 50u32 || output[50] != 99u8) return 6;
    for (u32 i = 0; i < 10u32; ++i) {
        u32 j = 5u32 * i;
        if (output[j] != 177u8 || output[j + 1u32] != 32u8 ||
            output[j + 2u32] != 4u32 * i || output[j + 3u32] != 19u8 ||
            output[j + 4u32] != 33u8) return 7;
    }
    input[6] = 255u8;
    if (scatter(output, input) != 7u32) return 8;
    output[0] = 5u8;
    if (wrap_index(output, input) != 6u32 || output[0] != 177u8 ||
        output[2] != 19u8 || output[5] != 177u8) return 9;
    u64 a[8] = {2u64, 1u64, 9u64, 7u64, 13u64, 3u64, 6u64, 5u64};
    u64 ix[9] = {7u64, 3u64, 1u64, 0u64, 9u64, 5u64, 2u64, 6u64, 4u64};
    u64 expected[10] = {0u64, 54u64, 64u64, 118u64, 144u64, 198u64, 208u64, 254u64, 288u64, 326u64};
    for (uptr n = 0; n <= 9uptr; ++n) {
        if (pairs(a, ix, n, 4uptr) != expected[n]) return 10;
    }
    u8 sequence[6] = {15u8, 64u8, 80u8, 94u8, 95u8, 128u8};
    if (classify(sequence, 6u32) != 1333u32) return 11;
    u8 samples[64];
    u32 history[64];
    for (u32 i = 0; i < 64u32; ++i) samples[i] = (u8)(i * 33u32 + 53u32);
    samples[60] = 255u8;
    if (prefixes(samples, 0xffffffecu32, 0xfffffffcu32) != 255598u32) return 12;
    if (prefixes_wide(samples, 0xffffffffffffffecu64, 0xfffffffffffffffcu64) !=
        255598u64) return 13;
    if (visible(samples, history, 0xffffffecu32, 0xfffffffcu32) != 255598u32) return 14;
    u32 sum = 0xffffffecu32;
    for (u32 i = 0; i < 64u32; ++i) {
        sum += samples[i];
        if (history[i] != sum) return 15;
    }
    if (backward(samples, 0u32, 200u32) != 4u32) return 16;
    if (backward(samples, 3u32, 7u32) != 7u32) return 17;
    if (backward(samples, 63u32, 24u32) != 3u32) return 18;
    if (backward(samples, 48u32, 0u32) != 11u32) return 19;
    if (backward(samples, 44u32, 256u32) != 0u32) return 20;
    if (backward(samples, 4294967295u32, 20u32) != 3u32) return 21;
    return 0;
}
