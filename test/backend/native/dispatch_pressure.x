// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 visits;

[[noinline, runtime_only]]
global u32 fold(u32 x, u32 y, u32 z, u32 n) {
    ++visits;
    return (x * 3u32 + y) ^ (z + n * 5u32);
}

// Both tables and the accumulators survive each call. In the inner
// loop, the index and the running total also cross the call.
#define PARAMETERS const u32 *stream, const u32 *data, const u32 *extra, u32 a, u32 b, u32 c
#define HANDLERS \
    HANDLE(0, done) return (a + b * 7u32) ^ c; \
    HANDLE(1, add) a += data[j]; goto next; \
    HANDLE(2, sub) b -= data[j]; goto next; \
    HANDLE(3, combine) c ^= data[j]; goto next; \
    HANDLE(4, times) a *= extra[j]; goto next; \
    HANDLE(5, swap) b ^= a + c; goto next; \
    HANDLE(6, step) c += b + word; goto next; \
    HANDLE(7, load) a ^= extra[j]; goto next; \
    HANDLE(8, update) b += c * 9u32; goto next; \
    HANDLE(9, shift) c >>= j; goto next; \
    HANDLE(10, call_one) b += fold(a, b, c, j) ^ word; goto next; \
    HANDLE(11, repeat) { \
        u32 total = extra[j]; \
        for (u32 i = 0; i < j; ++i) \
            total += fold(total, data[i], c, i) ^ extra[i]; \
        c += total + word; \
        goto next; \
    }

#define HANDLE(number, name) name:
[[noinline, runtime_only]]
global u32 indirect(PARAMETERS) {
    static const label targets[12] = {
        indirect::done, indirect::add, indirect::sub, indirect::combine,
        indirect::times, indirect::swap, indirect::step, indirect::load,
        indirect::update, indirect::shift, indirect::call_one, indirect::repeat
    };
    u32 word;
    u32 j;
next:
    word = *stream++;
    j = word >> 4u32;
    goto targets[word & 15u32];
    HANDLERS
}
#undef HANDLE

#define HANDLE(number, name) case number:
[[noinline, runtime_only]]
global u32 selection(PARAMETERS) {
    u32 word;
    u32 j;
next:
    word = *stream++;
    j = word >> 4u32;
    switch (word & 15u32) {
        HANDLERS
        default: return 0;
    }
}
#undef HANDLE

// Each inner loop starts at the same bias. The intervening calls must
// preserve that input as well as the running totals and the two tables.
[[noinline, runtime_only]]
global u32 accumulate(const u32 *left, const u32 *right, u32 bias, u32 passes) {
    u32 a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7;
    static const label targets[2] = {accumulate::done, accumulate::step};
    u32 n = 0;
next:
    goto targets[n < passes];
step: {
        a += fold(b, c, d, n);
        b ^= fold(e, f, g, n);
        u32 value = bias;
        for (u32 i = 0; i < (n & 3u32); ++i)
            value = fold(value, left[i], right[i], i);
        c += value + a;
        d ^= b + value;
        e += c ^ left[n & 3u32];
        f ^= d + right[n & 3u32];
        g += e + f;
        ++n;
        goto next;
    }
done:
    return a + b + c + d + e + f + g;
}

global u32 test_entry() {
    u32 stream[146];
    u32 tail[] = {1, 18, 35, 4, 5, 6, 39, 8, 25, 42, 1, 2, 3, 59, 17, 34, 51, 0};
    u32 data[] = {9, 12, 7, 5};
    u32 extra[] = {2, 3, 10, 11};
    // Toggle the same element twice per pair, then visit each handler.
    for (u32 i = 0; i < 128; ++i) stream[i] = 19;
    for (u32 i = 0; i < 18; ++i) stream[128 + i] = tail[i];
    if (indirect(stream, data, extra, 1, 20, 5) != 4957u32 || visits != 4) return 1;
    if (selection(stream, data, extra, 1, 20, 5) != 4957u32 || visits != 8) return 2;
    if (accumulate(data, extra, 97, 0) != 28 || visits != 8) return 3;
    if (accumulate(data, extra, 97, 1) != 750 || visits != 10) return 4;
    if (accumulate(data, extra, 97, 15) != 1626028795u32 || visits != 61) return 5;
    return 0;
}

global u32 test_main() { return test_entry(); }
