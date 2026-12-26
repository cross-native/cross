// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// More values cross the calls of these loops than the CPU preserves
// registers for, so PHIs keep frame homes, which share cells with other
// homes where lifetimes allow: a result may take the cell of the value its
// edge passes it. The back edges rotate the values; each sum is checked
// against the same recurrence run on an array.

volatile u32 seed = 7u32;

// A weak definition keeps calls to the ABI's clobbers.
[[noinline]] [[weak]] global u32 step(in u32 x) { return x * 3u32 + 1u32; }

[[noinline]] static u32 rotate(in u32 n) {
    u32 a = seed;
    u32 b = a + 1u32;
    u32 c = a + 2u32;
    u32 d = a + 3u32;
    u32 e = a + 4u32;
    u32 f = a + 5u32;
    u32 g = a + 6u32;
    u32 h = a + 7u32;
    u32 i = a + 8u32;
    u32 j = a + 9u32;
    u32 k = a + 10u32;
    u32 l = a + 11u32;
    for (u32 t = 0u32; t < n; ++t) {
        const u32 s = step(t);
        const u32 na = b + s;
        const u32 nb = c;
        const u32 nc = d ^ s;
        const u32 nd = e;
        const u32 ne = f + t;
        const u32 nf = g;
        const u32 ng = h * 3u32;
        const u32 nh = i - s;
        const u32 ni = j;
        const u32 nj = k;
        const u32 nk = l + step(s);
        const u32 nl = a;
        a = na;
        b = nb;
        c = nc;
        d = nd;
        e = ne;
        f = nf;
        g = ng;
        h = nh;
        i = ni;
        j = nj;
        k = nk;
        l = nl;
    }
    return a + 2u32 * b + 3u32 * c + 5u32 * d + 7u32 * e + 11u32 * f + 13u32 * g +
           17u32 * h + 19u32 * i + 23u32 * j + 29u32 * k + 31u32 * l;
}

[[noinline]] static u32 rotate_array(in u32 n) {
    u32 v[12];
    for (u32 x = 0u32; x < 12u32; ++x) v[x] = seed + x;
    for (u32 t = 0u32; t < n; ++t) {
        const u32 s = step(t);
        u32 w[12];
        w[0] = v[1] + s;
        w[1] = v[2];
        w[2] = v[3] ^ s;
        w[3] = v[4];
        w[4] = v[5] + t;
        w[5] = v[6];
        w[6] = v[7] * 3u32;
        w[7] = v[8] - s;
        w[8] = v[9];
        w[9] = v[10];
        w[10] = v[11] + step(s);
        w[11] = v[0];
        for (u32 x = 0u32; x < 12u32; ++x) v[x] = w[x];
    }
    const u32 weights[12] = { 1u32, 2u32, 3u32, 5u32, 7u32, 11u32, 13u32, 17u32, 19u32, 23u32, 29u32, 31u32 };
    u32 r = 0u32;
    for (u32 x = 0u32; x < 12u32; ++x) r = r + weights[x] * v[x];
    return r;
}

// Values that branches spill on different paths meet at PHIs.
[[noinline]] static u32 branches(in u32 n) {
    u32 p = seed;
    u32 q = p * 5u32;
    u32 r = p ^ 0x55u32;
    u32 m = p + 100u32;
    u32 total = 0u32;
    for (u32 t = 0u32; t < n; ++t) {
        u32 x0 = step(p + t);
        u32 x1 = step(q);
        u32 x2 = step(r);
        u32 x3 = step(m);
        u32 x4 = step(x0 ^ x1);
        u32 x5 = step(x2 + x3);
        u32 x6 = step(x4 - x5);
        u32 x7 = step(x6);
        u32 x8 = step(x7 + x0);
        u32 x9 = step(x8 + x1);
        if ((t & 1u32) != 0u32) {
            p = x9 + x2;
            q = x8 - x3;
            r = x7 ^ x4;
            m = x6 + x5;
        } else {
            p = x3 + x9;
            q = x2 ^ x8;
            r = x1 - x7;
            m = x0 + x6 * 2u32;
        }
        total = total + p + q + r + m + x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7 + x8 + x9;
    }
    return total;
}

[[noinline]] static u32 branches_array(in u32 n) {
    u32 state[4];
    state[0] = seed;
    state[1] = seed * 5u32;
    state[2] = seed ^ 0x55u32;
    state[3] = seed + 100u32;
    u32 total = 0u32;
    for (u32 t = 0u32; t < n; ++t) {
        u32 x[10];
        x[0] = step(state[0] + t);
        x[1] = step(state[1]);
        x[2] = step(state[2]);
        x[3] = step(state[3]);
        x[4] = step(x[0] ^ x[1]);
        x[5] = step(x[2] + x[3]);
        x[6] = step(x[4] - x[5]);
        x[7] = step(x[6]);
        x[8] = step(x[7] + x[0]);
        x[9] = step(x[8] + x[1]);
        if ((t & 1u32) != 0u32) {
            state[0] = x[9] + x[2];
            state[1] = x[8] - x[3];
            state[2] = x[7] ^ x[4];
            state[3] = x[6] + x[5];
        } else {
            state[0] = x[3] + x[9];
            state[1] = x[2] ^ x[8];
            state[2] = x[1] - x[7];
            state[3] = x[0] + x[6] * 2u32;
        }
        total = total + state[0] + state[1] + state[2] + state[3];
        for (u32 y = 0u32; y < 10u32; ++y) total = total + x[y];
    }
    return total;
}

struct Row { u64 head; u64 cells[6]; };
global i8 marks[16];
global u8 levels[33];
global i64 masks[16];
global struct Row rows[5];

// Peeling the exchange leaves halfwords that trade places in registers, one
// of them with the word of a frame home.
[[noinline]] global u32 exchange(u32 count, u32 b) {
    u16 line[16] = { 57474, 38022, 4423, 0, 3 };
    u32 i = 0;
    while (i != 24) {
        for (i64 j = 0, k = 15; j < k; j++, k--) {
            u16 t = line[j];
            line[j] = line[k];
            line[k] = t;
        }
        for (i32 n = 2; n != 18; n++) {
            masks[n - 2] &= levels[i] ^ (b - 1);
            levels[n] = 1;
        }
        u16 m = (u16)count;
        for (u16 x = 0; x < m; x++)
            rows[4].cells[4] = marks[x + 1] > 3 ? marks[x + 1] : (3 + x) >> 5;
        i += 4;
    }
    return line[0] + line[1] + line[2] + line[4] + seed;
}

global u32 test_entry() {
    for (u32 n = 0; n < 16; ++n) masks[n] = -1;
    marks[5] = 9;
    if (exchange(5, 8) != 57474 + 38022 + 4423 + 3 + 7 || rows[4].cells[4] != 9) return 40u32;
    for (u32 n = 0; n < 16; ++n) if (masks[n] != 6 || levels[n + 2] != 1) return 41u32;
    for (u32 n = 0u32; n < 9u32; ++n) {
        if (rotate(n) != rotate_array(n)) return 1u32 + n;
        if (branches(n) != branches_array(n)) return 20u32 + n;
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
