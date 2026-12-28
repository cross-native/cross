// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each table is used on just a few arms. The stream feeds every jump.
global u32 fold(u32 x, u32 y, u32 z);

[[noinline, runtime_only]]
global u32 scan(const u32 *stream, const u32 *values, u32 x) {
    const u32 *a0 = values + values[0];
    const u32 *a1 = values + values[1];
    const u32 *a2 = values + values[2];
    const u32 *a3 = values + values[3];
    const u32 *a4 = values + values[4];
    const u32 *a5 = values + values[5];
    const u32 *a6 = values + values[6];
    u32 word;
    u32 idx = 0;
next:
    word = stream[idx++];
    switch (word & 15) {
    case 0: return x;
    case 1: x ^= (a2[word >> 4] + a0[x & 3]) * 2; goto next;
    case 2: x -= (a3[word >> 4] + a1[x & 3]) * 3; goto next;
    case 3: x += fold(a2[x & 3], a4[word >> 4], word); goto next;
    case 4: x ^= (a5[word >> 4] + a3[x & 3]) * 5; goto next;
    case 5: x -= (a6[word >> 4] + a4[x & 3]) * 6; goto next;
    case 6: x += fold(a5[x & 3], a0[word >> 4], word); goto next;
    case 7: x ^= (a1[word >> 4] + a6[x & 3]) * 8; goto next;
    case 8: x -= (a2[word >> 4] + a0[x & 3]) * 9; goto next;
    case 9: x += fold(a1[x & 3], a3[word >> 4], word); goto next;
    case 10: x ^= (a4[word >> 4] + a2[x & 3]) * 11; goto next;
    case 11: x -= (a5[word >> 4] + a3[x & 3]) * 12; goto next;
    case 12: x += fold(a4[x & 3], a6[word >> 4], word); goto next;
    case 13: x ^= (a0[word >> 4] + a5[x & 3]) * 14; goto next;
    case 14: x -= (a1[word >> 4] + a6[x & 3]) * 15; goto next;
    case 15: x += fold(a0[x & 3], a2[word >> 4], word); goto next;
    default: return 0;
    }
}

typedef struct Point { f32 x, y; } Point;
typedef struct Bounds { Point start, end; } Bounds;

[[noinline, runtime_only]]
global void copy_bounds(Bounds *slots) {
    slots[1] = slots[0];
}

typedef union Payload { u64 word; f64 number; } Payload;
typedef struct Padded { Payload value; u8 tag; } Padded;

[[noinline, runtime_only]]
global void copy_padded(Padded *slots) {
    slots[1] = slots[0];
}

typedef struct Tagged { Payload value; u64 kind; } Tagged;

[[noinline, runtime_only]]
global void duplicate(Tagged *slots) {
    slots[1] = slots[0];
}

// The second handler is entered by both dispatch and fallthrough.
[[noinline, runtime_only]]
global u32 mixed(const u8 *pc, u32 *sp) {
    static const label map[4] = {done, twice, add, push};
    goto map[*pc++ & 3];
twice:
    sp[-1] *= 2;
add:
    sp[-1] += *pc++;
    goto map[*pc++ & 3];
push:
    *sp++ = *pc++;
    goto map[*pc++ & 3];
done:
    return sp[-1];
}

global u32 test_main() {
    u8 bytes[7] = {3, 4, 1, 6, 2, 3, 0};
    u32 output[1];
    if (mixed(bytes, output) != 17 || output[0] != 17) return 3;
    Tagged slots[2];
    slots[0].value.word = 0xf123456789abcdefu64;
    slots[0].kind = 27;
    duplicate(slots);
    if (slots[1].kind != 27 || slots[1].value.word != slots[0].value.word) return 2;
    u32 values[12] = {7, 3, 1, 5, 0, 8, 4, 13, 10, 15, 11, 23};
    u32 ops[16] = {17, 34, 51, 4, 21, 38, 55, 8, 25, 42, 59, 12, 29, 46, 63, 0};
    return scan(ops, values, 41) != 4294966970u32;
}
