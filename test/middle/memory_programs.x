// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Kernels that random programs over arrays and records led to.

struct Item { i64 first; i64 second; i16 parts[7]; u32 count; u32 flags : 29; i16 last; };
struct Pair { i64 value; u32 rest[5]; };
struct Image { i64 words[3]; i8 head[5]; u32 rest; u8 tail[16]; i8 ends[3]; };

static struct Item items[7] = { { 5, 6, { 1, 2, 3 }, 7, 8, 9 }, { 15, 16, { 11, 12, 13 }, 17, 18, 19 } };
static struct Pair pairs[3][2] = { { { 3, { 1, 2 } } }, { { 4, { 3 } } }, { { -0x100000007i64, { 5 } } } };
static volatile u32 observed;
static struct Image images[7];
static i8 marks[16] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static i64 longs[20] = { 9, 8, 7, 6, 5 };
static u32 selector = 1;
static u32 toggle;
static const i16 deltas[16] = { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3 };
static i8 step = 2;
static i32 sums[33];
static i32 table[33] = { 9, 8, 7, 6, 5, 4, 3, 2, 1 };
static u8 bytes[8] = { 1, 197, 1, 217, 2, 1, 2, 76 };
static i8 guards[12];
static struct Item more[7];

static u32 mix(u32 x, i32 y) { return x * 31 + (u32)y; }
static u32 (*const mixers[4])(u32, i32) = { mix, mix, mix, mix };
[[noinline]] static u32 through(u32 at, u32 x, i32 y) { return mixers[at & 3](x, y); }
// A value and its low byte stay in one register across a call.
[[noinline]] global u32 narrowed_copy(u32 a, u32 b) {
    i32 words[16] = { 0 };
    bool set[16] = { 0 };
    u8 low = (u8)observed;
    switch (a & 15) {
    case 0:
        b ^= through(1, (u32)sums[0], 11);
        i16 one = 1;
        switch (observed) {
        case 255:
            set[one + 2] = 1;
            low &= (u8)one;
        }
    }
    return low ^ (u32)words[5] ^ set[3];
}

// The low half of a doubleword goes to a volatile word.
[[noinline]] global u32 narrow_store(u32 row) {
    observed = pairs[2][0].value;
    const u32 first = observed;
    observed = pairs[row][0].value;
    return first ^ (observed << 8);
}

// The words of the copy pass through a scratch register beside the
// multiplication that scales the index.
[[noinline]] global i32 copy_items(u32 bits, i32 from) {
    i32 end = (i32)(bits & 1) + 2;
    i32 at = 2;
    while (at < end) {
        items[at] = items[from & 3];
        at += 1;
    }
    return (i32)(items[2].first + items[2].second * 100) + items[2].parts[2] + (i32)items[2].flags + items[2].last;
}

[[noinline]] static u32 weigh(i32 a, i32 b) { return (u32)(a * 3 + b); }

// A byte that a call takes and a comparison reads as a doubleword.
[[noinline]] global u32 two_widths(i64 limit) {
    u32 total = 0;
    for (u32 i = 0; i != 7; i += 1) {
        if (limit == step) break;
        total += weigh(step, (i32)i);
    }
    return total;
}

[[noinline]] global u32 nested_widths(u32 a, u32 b, u32 c) {
    b = weigh((i32)(b * a), (u8)c);
    for (i32 i = 0; i < 7; i += 3) {
        if ((i32)c < items[i].first) b += weigh((i32)a, i);
    }
    return a ^ b ^ c;
}

// Signed halfwords that live in the frame.
[[noinline]] global u32 many_streams(u32 a, u32 b, u32 c) {
    i16 parts[8] = { 101, 2, -10874, 2, -5, 6, -7, 8 };
    i32 n = 7;
    for (i32 i = n; i-- > 0;) {
        u32 m = (u32)(more[i].count & 3);
        for (u32 k = m; k-- > 0;) {
            sums[i + k] ^= b;
            a += (u32)(i32)parts[k];
        }
        if (guards[1]) continue;
        a = c;
        for (i64 k = 3; k >= 2; k--) {
            sums[i + 3] = (i32)((u32)parts[k] - (u32)table[k * 2 - 3]);
            for (u8 j = 0; j < 31; j += 1) {
                a += (u32)(table[j] | sums[j]);
                more[1].second = (i32)((u32)bytes[k + 3] + (u32)table[k * 3 - 3]);
            }
            bytes[k] = (u8)(parts[i + 1] ^ bytes[k]);
        }
    }
    return a ^ (u32)parts[7];
}

// The only call is a tail call, and just the loop needs preserved registers.
[[noinline]] static u32 fill_images(u32 n, u32 x, i64 y) {
    if (n == 0) return x;
    for (u8 i = 0; i < 8; i += 3) {
        images[0] = (struct Image){ .words = { (i64)1 }, .head = { (i8)(observed + 1) }, .rest = (u32)(y % 7),
            .tail = { (u8)deltas[13 - i], (u8)(longs[16 - i] ^ i), (u8)x, 1, (u8)((u32)i << (observed & 31)),
                (u8)((toggle != 1) ? i : y), (u8)y, (u8)x, (u8)(longs[1] + 7), (u8)(marks[i] ^ selector), 1, (u8)x,
                (u8)(u16)y, (u8)x, 1, (u8)((u64)x * (u64)y) },
            .ends = { (i8)longs[selector & 15], (i8)x, (i8)y } };
    }
    return fill_images(n - 1, (u32)deltas[n], (i64)n);
}
global i32 test_entry() {
    if (narrow_store(1) != (0xfffffff9 ^ 0x400)) return 1;
    if (copy_items(0, 1) != 0) return 2;
    if (copy_items(1, 1) != 1665) return 3;
    if (two_widths(2) != 0 || two_widths(5) != 63) return 4;
    if (nested_widths(3, 4, 1) != 44) return 5;
    if (many_streams(1, 2, 3) != 4294825877) return 6;
    if (fill_images(4, 5, 1) != 1) return 7;
    observed = 0x1ff;
    if (narrowed_copy(1, 2) != 0xff) return 9;
    observed = 255;
    if (narrowed_copy(16, 2) != 0) return 10;
    if (images[0].tail[0] != 6 || images[0].tail[12] != 2 || images[0].tail[15] != 8 || images[0].ends[0] != 8) return 8;
    return 0;
}
global u32 test_main() { return (u32)test_entry(); }
