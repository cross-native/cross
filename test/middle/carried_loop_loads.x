// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u8 palette[32];

[[noinline]]
global u32 carried_one(in const u8 *data, in uptr n, in uptr step) {
    uptr index = 0;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        u32 value = data[index];
        total += value + (u32)i;
        if ($::expect(i != 7, 1)) continue;
        if (step == 0) break;
        index = step;
    }
    return total;
}

[[noinline]]
global u32 carried_pointer(in const u8 *a, in const u8 *b, in uptr n) {
    const u8 *p = a;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        total += *p;
        if ($::expect(i != 7, 1)) continue;
        if (a == b) break;
        p = b;
    }
    return total;
}

[[noinline]]
global u32 carried_several(in const u8 *data, in uptr n, in uptr step) {
    uptr index = 0;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        total += data[index] ^ (u32)i;
        if ($::expect(i == 7, 0)) {
            if (step == 0) break;
            index = step;
        } else if ($::expect(i == 23, 0)) {
            if (step == 1) break;
            index = step + 2;
        }
    }
    return total;
}

[[noinline]]
global u32 carried_backedge(in const u8 *data, in uptr n, in uptr step) {
    if (n == 0) return 0;
    uptr index = 0;
    uptr i = 0;
    u32 total = 0;
    do {
        total += data[index] * ((u32)i + 1);
        ++i;
        if ($::expect(i != 8, 1)) continue;
        if (step == 0) break;
        index = step;
    } while (i < n);
    return total;
}

[[noinline]]
static void overwrite(in u8 *data, in uptr index) {
    data[index] += 9;
}

[[noinline]]
global u32 carried_store(in u8 *data, in uptr n) {
    uptr index = 0;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        total += data[index];
        if (i == 3) data[i - 3] += 4;
        if ($::expect(i == 7, 0)) {
            if (n == 8) break;
            index = 1;
        }
    }
    return total;
}

[[noinline]]
global u32 carried_call(in u8 *data, in uptr n) {
    uptr index = 0;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        total += data[index];
        if (i == 3) overwrite(data, i - 3);
        if ($::expect(i == 7, 0)) {
            if (n == 8) break;
            index = 1;
        }
    }
    return total;
}

[[noinline]]
global u32 carried_may_fault(in const u8 *data, in const u8 *invalid, in uptr n) {
    const u8 *next = data;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        if (i < 8) total += *next;
        if ($::expect(i == 7, 0)) {
            if (invalid == data) break;
            next = invalid;
        }
    }
    return total;
}

[[noinline]]
global u32 carried_nested(in const u8 *data, in uptr n, in uptr step) {
    uptr index = 0;
    u32 total = 0;
    for (uptr i = 0; i < n; ++i) {
        total += data[index];
        if ($::expect((i & 7) != 7, 1)) continue;
        uptr j = 0;
        for (; j < step && data[j] > (u8)i; ++j) total += (u32)j;
        if (j == 0) break;
        index = j;
    }
    return total;
}

[[noinline]]
global u32 carried_pressure(in const u8 *data, in uptr n, in uptr step,
                            in u32 a, in u32 b, in u32 c, in u32 d,
                            in u32 e, in u32 f, in u32 g, in u32 h) {
    u32 aa = a + e;
    u32 bb = b + f;
    u32 cc = c + g;
    u32 dd = d + h;
    u32 ee = a ^ f;
    u32 ff = b ^ g;
    u32 gg = c ^ h;
    u32 hh = d ^ e;
    uptr index = 0;
    for (uptr i = 0; i < n; ++i) {
        u32 value = data[index];
        a = 3 * a + value + hh;
        b = 5 * b + value + a;
        c = 7 * c + value + b;
        d = 9 * d + value + c;
        e = 11 * e + value + d;
        f = 13 * f + value + e;
        g = 17 * g + value + f;
        h = 19 * h + value + g;
        aa = 23 * aa + value + h;
        bb = 29 * bb + value + aa;
        cc = 31 * cc + value + bb;
        dd = 37 * dd + value + cc;
        ee = 41 * ee + value + dd;
        ff = 43 * ff + value + ee;
        gg = 47 * gg + value + ff;
        hh = 53 * hh + value + gg;
        if ($::expect(i == 7, 0)) {
            if (step == 0) break;
            index = step;
        }
    }
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h ^ aa ^ bb ^ cc ^ dd ^ ee ^ ff ^ gg ^ hh;
}

global i32 test_entry() {
    for (uptr i = 0; i < 32; ++i) palette[i] = (u8)(2 * i + 17);
    if (carried_one(palette, 40, 3) != 1652) return 1;
    if (carried_one((const u8 *)0, 0, 3) != 0) return 2;
    uptr invalid = (uptr)0 - (uptr)palette;
    if (carried_one(palette, 8, invalid) != 164) return 3;
    if (carried_several(palette, 40, 3) != 908) return 4;
    if (carried_backedge(palette, 40, 3) != 18644 ||
        carried_backedge(palette, 8, invalid) != 612) return 5;
    if (carried_may_fault(palette, (const u8 *)0, 40) != 136) return 6;
    if (carried_nested(palette, 12, 3) != 231) return 7;
    if (carried_pressure(palette, 40, 3, 1, 2, 3, 4, 5, 6, 7, 8) != 0x9b08d6e1u32) return 8;
    if (carried_store(palette, 40) != 760) return 9;
    palette[0] = 17;
    if (carried_call(palette, 40) != 780) return 10;
    palette[0] = 17;
    if (carried_pointer(palette, (const u8 *)0, 8) != 136 ||
        carried_pointer((const u8 *)0, palette, 0) != 0 ||
        carried_pointer(palette, &palette[3], 12) != 228) return 11;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
