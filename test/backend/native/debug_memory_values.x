// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[32];
global volatile u32 observed;
[[noinline]] static u32 look(const u32* p) { return *p * 3 + observed; }

// The next assignment replaces the first one before anything reads it.
global u32 overwritten(u32 x) {
    u32 h = 1;
    u32 again = 0;
    again = x ^ 9;
    h += look(&again);
    return h;
}

// Between the calls the variable has its value in a register.
global u32 between(u32 a, u32 b) {
    u32 kept = a;
    u32 h = look(&kept);
    kept = kept * 5 + b;
    h ^= kept >> 3;
    observed = h;
    kept += h & 7;
    h += look(&kept);
    return h * 7 + kept;
}

struct Node { u32 key; u16 low, high; };
[[noinline]] static u32 path(const struct Node* p, const u16* start, u32 key) {
    u32 k = *start;
    for (u32 depth = 0; k != 0 && depth < 9; depth++) k = key < p[k].key ? p[k].low : p[k].high;
    return k;
}

// The remainder takes longer than what the call needs.
global u32 waiting(u32 a, u32 b, u32 c) {
    struct Node tree[12];
    for (u32 at = 1; at < 12; at++) {
        tree[at].key = b * at;
        tree[at].low = (u16)(at - 1);
        tree[at].high = (u16)(at / 2);
    }
    u16 origin = (u16)(c % 12);
    return path(tree, &origin, a) + 37 * path(tree, &origin, b);
}

// Nothing reads the counter after the loop, which goes.
global u32 idle(u32 a) {
    u32 count = 0;
    while (count != 7) {
        u32 unread = table[count];
        count++;
    }
    observed = a;
    return a * 3;
}

// The jump behind the arm has no stop at the test.
global u32 arms(u32 x, u32 h) {
    x += 4;
    if (h > 40) {
        for (u32 at = 2; at < 7; at++) x += table[at];
    ended: ;
        h -= table[3];
    }
    return h * x;
}

// The last argument is on the stack.
[[noinline]] static u32 narrow(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 i, u32 j, u32 k, u32 l, u32 m,
                               u32 n, u32 o, i16 last, i16 other) {
    observed = (u32)(a + b + c + d + e + f + g + i) + j + k + l + m + n + o;
    u32 h = (u32)last;
    return h * 5 + (u32)other;
}
global u32 narrow_one(u64 a, u32 b) {
    return narrow(a, a, a, a, a, a, a, a, b, b, b, b, b, b, (i16)b, (i16)(b + 1));
}

// Both arms end alike and share that code.
global u32 alike(u32 x, u32 y) {
    u32 side;
    if (x > y) {
        side = 5;
        observed = side;
        table[x & 31] = y * 3 + 1; // First end
        return table[y & 31] + 2;
    }
    side = 9;
    observed = side;
    table[x & 31] = y * 3 + 1; // Second end
    return table[y & 31] + 2;
}

// The calls may share their code, but only the last argument is common.
[[noinline]] static u32 consume(u32 a, u32 b, u32 c) {
    observed = a + b;
    u32 h = observed;
    observed = h * c;
    return h ^ observed;
}
global u32 passes(u32 a, u32 b) {
    if (a > b) {
        observed = a ^ 1;
        return consume(a, 3, b) * 3 + 1;
    }
    observed = b * 7;
    return consume(b, 7, b) * 3 + 1;
}

// The record is read and changed where it arrives.
struct Block { u32 w[64]; };
[[noinline]] global u32 in_place(u32 a, struct Block given, u32 i) {
    observed = a + 2;
    given.w[1] += a;
    observed = i; // Inspect given
    return given.w[i & 63] * 3 + given.w[1];
}

// Without hardware floating point the constant takes two instructions.
global volatile f32 kept;
[[noinline]] static u32 look_real(const f32* p) { return (u32)(i32)*p * 3 + observed; }
global u32 constant(u32 a, u32 b) {
    observed = a * 5 + b;
    f32 whole = 667.0f32;
    observed = b * 3 + a;
    kept = whole;
    f32 other = whole;
    u32 h = look_real(&other);
    kept = whole;
    return h + a;
}

// The step runs in the slot of the branch to the arm.
global u32 merged(const u32* x, const u32* y, u32 n, u32 m) {
    u32 left = 0, right = 0;
    while (left < n && right < m) {
        u32 v = 0;
        if (right >= m || (left < n && x[left] < y[right]))
            v = x[left++];
        else
            v = y[right++];
        table[(left + right) & 31] = v;
    }
    return left * 3 + right;
}
