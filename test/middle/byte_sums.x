// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bytes and words computed in i32 of which only the low part is kept, with
// one side in memory.
#define SUM [[noinline]] global

SUM u8 add(const u8 *a, u32 b) { return (u8)(*a + b); }
SUM u8 added(const u8 *a, const u8 *b) { return (u8)(*a + *b); }
SUM i8 subtract(const i8 *a, i8 b) { return (i8)(b - *a); }
SUM u8 mask(const u8 *a, u32 b) { return (u8)(b & *a); }
SUM u8 join(const u8 *a, u64 b) { return (u8)(*a | b); }
SUM u8 flip(const i8 *a, i32 b) { return (u8)((*a ^ b) & 0x1ff); }
SUM u16 word(const u16 *a, u32 b) { return (u16)(*a + b); }
SUM i16 half(const i16 *a, i32 b) { return (i16)(b - *a); }

// The byte is on the left of a subtraction, wider than the result, read
// twice, or volatile.
SUM u8 reversed(const u8 *a, u32 b) { return (u8)(*a - b); }
SUM u8 low(const u16 *a, u32 b) { return (u8)(*a + b); }
SUM u32 twice(const u8 *a, u32 b) { const u32 v = *a; return (u8)(v + b) + (v << 8); }
SUM u8 device(const volatile u8 *a, u32 b) { return (u8)(*a + b); }

SUM void unfilter(u8 *line, const u8 *raw, const u8 *prior, i32 n, i32 step, u32 kind) {
    switch (kind) {
    case 1:
        for (i32 i = step; i < n; ++i) line[i] = (u8)(raw[i] + line[i - step]);
        break;
    case 2:
        for (i32 i = step; i < n; ++i) line[i] = (u8)(raw[i] + prior[i]);
        break;
    case 3:
        for (i32 i = step; i < n; ++i) line[i] = (u8)(raw[i] + ((prior[i] + line[i - step]) >> 1));
        break;
    case 4:
        for (i32 i = step; i < n; ++i) {
            const i32 a = line[i - step], b = prior[i], c = prior[i - step], t = a + b - c;
            const i32 pa = t < a ? a - t : t - a, pb = t < b ? b - t : t - b, pc = t < c ? c - t : t - c;
            line[i] = (u8)(raw[i] + (pa <= pb && pa <= pc ? a : pb <= pc ? b : c));
        }
        break;
    default:
        for (i32 i = step; i < n; ++i) line[i] = raw[i];
        break;
    }
}

SUM u32 squares(u8 *mark, const u8 *from, u8 n, u32 k) {
    u32 sum = 0;
    for (u8 y = 0; y < n; ++y)
        for (u8 x = 0; x < n; ++x)
            if (!((x + y) & 1)) {
                mark[y] ^= (u8)(0x80 >> (x & 7));
                sum += from[x] * k;
            }
    return sum;
}

// The same in 32 bits, with nothing to narrow.
static volatile u32 wide;
[[noinline]] static u32 cut(u32 v, u32 bits) { wide = v; return wide & ((1u32 << bits) - 1u32); }

[[noinline]] static u32 reference(u32 *line, const u8 *raw, const u8 *prior, i32 n, i32 step, u32 kind) {
    u32 sum = 0;
    for (i32 i = step; i < n; ++i) {
        const i32 a = (i32)line[i - step], b = prior[i], c = prior[i - step], t = a + b - c;
        i32 add = 0;
        if (kind == 1) add = a;
        if (kind == 2) add = b;
        if (kind == 3) add = (a + b) / 2;
        if (kind == 4) {
            i32 best = 1000;
            const i32 near[3] = { a, b, c };
            for (i32 j = 0; j < 3; ++j) {
                const i32 d = t < near[j] ? near[j] - t : t - near[j];
                if (d < best) { best = d; add = near[j]; }
            }
        }
        line[i] = cut(raw[i] + (u32)add, 8);
        sum = sum * 31 + line[i];
    }
    return sum;
}

global i32 test_main() {
    for (u32 i = 0; i < 256; i += 5) {
        const u8 byte = (u8)i;
        const i8 small = (i8)byte;
        const u16 pair = (u16)(i * 259 + 7);
        const i16 signed_pair = (i16)pair;
        for (u32 k = 0; k < 12; ++k) {
            const u32 b = k * 0x01234567u32 + (k << 7);
            const u8 other = (u8)b;
            if (add(&byte, b) != cut(i + b, 8) || added(&byte, &other) != cut(i + (b & 255), 8)) return 1;
            if ((u8)subtract(&small, (i8)other) != cut((b & 255) - i, 8)) return 2;
            if (mask(&byte, b) != cut(i & b, 8) || join(&byte, b) != cut(i | b, 8) || flip(&small, (i32)b) != cut(i ^ b, 8)) return 3;
            if (word(&pair, b) != cut(pair + b, 16) || (u16)half(&signed_pair, (i32)(b & 0xffff)) != cut((b & 0xffff) - pair, 16)) return 4;
            if (reversed(&byte, b) != cut(i - b, 8) || low(&pair, b) != cut(pair + b, 8)) return 5;
            if (twice(&byte, b) != cut(i + b, 8) + i * 256 || device(&byte, b) != cut(i + b, 8)) return 6;
        }
    }
    static u8 line[96], raw[96], prior[96];
    static u32 check[96];
    u32 random = 12345;
    for (u32 kind = 0; kind < 5; ++kind)
        for (i32 step = 1; step < 9; ++step) {
            for (u32 i = 0; i < 96; ++i) {
                random = random * 1103515245u32 + 12345u32;
                raw[i] = (u8)(random >> 16);
                prior[i] = (u8)(random >> 24);
                line[i] = (u8)i;
                check[i] = i;
            }
            unfilter(line, raw, prior, 96, step, kind);
            reference(check, raw, prior, 96, step, kind);
            for (u32 i = 0; i < 96; ++i) if (line[i] != check[i]) return 7;
        }
    static u8 mark[9], from[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    if (squares(mark, from, 9, 3) != 5 * 75 + 4 * 60) return 8;
    for (u32 y = 0; y < 9; ++y) if (mark[y] != (y & 1 ? 0x55 : 0x2a)) return 9;
    return 0;
}

global i32 test_entry() { return test_main(); }
