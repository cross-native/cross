// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The second subscript reuses the first one's wide index across the
// switch. The narrow selector dies at the dispatch.
[[noinline]] global u32 update(u32 n, u32 *p, u8 *table) {
    if (!table[n]) *p += 7;
    switch (n) {
    case 0: p[0] += 1; break;
    case 1: p[1] += 3; break;
    case 2: p[2] += 7; break;
    case 3: p[0] *= 3; break;
    case 4: p[1] *= 8; break;
    case 5: p[2] += 6; break;
    case 6: p[0] += 5; break;
    case 7: p[1] *= 6; break;
    case 8: p[2] *= 5; break;
    case 9: p[0] *= 9; break;
    }
    return table[n];
}

// The value that a narrow selector is part of outlives the dispatch, which
// must not extend or rebase the selector in place.
[[noinline]] global u32 low_byte(u32 x, u32 y) {
    u32 r;
    switch ((u8)x) {
    case 0: r = y * 3; break;
    case 1: r = y ^ 77; break;
    case 2: r = y / 7; break;
    case 3: r = y << 3; break;
    case 4: r = y + 9; break;
    case 5: r = y % 13; break;
    case 6: r = ~y; break;
    case 7: r = y - 40; break;
    default: r = 5;
    }
    return r + x;
}

[[noinline]] global u64 middle_word(u64 x, u64 y) {
    u64 r;
    switch ((u16)x) {
    case 310: r = y * 3; break;
    case 311: r = y ^ 77; break;
    case 312: r = y / 7; break;
    case 313: r = y << 3; break;
    case 314: r = y + 9; break;
    case 315: r = y % 13; break;
    case 316: r = ~y; break;
    case 317: r = y - 40; break;
    default: r = 5;
    }
    return r + x;
}

// The bias of this range needs a register of its own.
[[noinline]] global u64 far_range(u64 x, u64 y) {
    u64 r;
    switch (x) {
    case 0x123456789a0u64: r = y * 3; break;
    case 0x123456789a1u64: r = y ^ 77; break;
    case 0x123456789a2u64: r = y / 7; break;
    case 0x123456789a3u64: r = y << 3; break;
    case 0x123456789a4u64: r = y + 9; break;
    case 0x123456789a5u64: r = y % 13; break;
    case 0x123456789a6u64: r = ~y; break;
    case 0x123456789a7u64: r = y - 40; break;
    default: r = 5;
    }
    return r + x;
}

static u64 arm(u64 n, u64 y) {
    return n == 0 ? y * 3 : n == 1 ? y ^ 77 : n == 2 ? y / 7 : n == 3 ? y << 3 :
        n == 4 ? y + 9 : n == 5 ? y % 13 : n == 6 ? ~y : n == 7 ? y - 40 : 5;
}

static i32 check_live() {
    for (u32 n = 0; n < 10; ++n) {
        u64 y = 70 + n;
        if (low_byte(0x89abcd00u32 + n, (u32)y) != (u32)arm(n, y) + 0x89abcd00u32 + n) return 1;
        u64 word = 0xfedc00000000u64 + 310 + n;
        if (middle_word(word, y) != arm(n, y) + word) return 1;
        u64 far = 0x123456789a0u64 + n;
        if (far_range(far, y) != arm(n, y) + far) return 1;
    }
    return 0;
}

// More values live across the dispatch than registers remain.
[[noinline]] global u32 machine(const u8 *p, const u32 *v) {
    u32 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6];
    u32 h = v[7], i = v[8], j = v[9], k = v[10], l = v[11], m = v[12], n = v[13];
    u64 steps = v[0];
    u8 last = 0;
    for (;; ++p) {
        u8 op = *p;
        steps += 7;
        switch (op) {
        case 0: a += 2; break;
        case 1: b += 3; break;
        case 2: c += 4; break;
        case 3: d += 5; break;
        case 4: e += 6; break;
        case 5: f += 7; break;
        case 6: g += 8; break;
        case 7: h += 9; break;
        case 8: i += 10; break;
        case 9: j += 11; break;
        case 10: k += 12; break;
        case 11: l += 13; break;
        case 12: m += op; break;
        case 13: n += (u32)op + last; break;
        default:
            return a + b*2 + c*3 + d*4 + e*5 + f*6 + g*7 + h*8 + i*9 + j*10 +
                k*11 + l*12 + m*13 + n*14 + (u32)steps + last;
        }
        last = op;
    }
}

static i32 check_machine() {
    u32 v[14];
    u8 ops[65];
    u32 expected = 0, last = 0;
    for (u32 i = 0; i < 14; ++i) {
        v[i] = i*7 + 1;
        expected += v[i]*(i+1);
    }
    for (u32 i = 0; i < 64; ++i) {
        u32 j = (i*11) % 14;
        ops[i] = (u8)j;
        expected += (j < 12 ? j+2 : j == 12 ? 12 : j+last)*(j+1);
        ops[i+1] = 255;
        last = j;
        if (machine(ops, v) != expected + 7*(i+2) + v[0] + last) return 1;
    }
    return 0;
}

global i32 test_entry() {
    if (check_live() || check_machine()) return 1;
    u8 table[11] = {0,1,2,3,4,5,6,7,8,9,10};
    u32 values[3] = {0,0,0};
    for (u32 n = 0; n < 11; ++n) {
        if (update(n, values, table) != n) return 1;
    }
    return values[0] != 261 || values[1] != 144 || values[2] != 65;
}
