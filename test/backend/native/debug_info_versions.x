// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[32];
global volatile u32 observed;
global u32 external(u32 x);
[[noinline]] static u32 mix(u32 a, u32 b) { observed = a; return a * 3 ^ b; }

// The sum is computed last, after both assignments that follow it. The
// first loop unrolls, which joins the second one's step to its body.
global u32 gather(u32 count, u32 a, u32 b, u32 seed) {
    u32 sum = seed;
    for (u32 k = 0; k < 2; k++) sum = sum * 5 + table[k + 16];
    u32 first = a;
    u32 second = b;
    for (u32 at = 0; at < count; at++) {
        sum += at + table[a & 15];
        first = (((first ^ b) ^ a) & first) + at;
        second = table[second & 15] + at;
    }
    return sum + first * second;
}

static void split(u32* first_part, u32* second_part, u32 word) {
    *first_part = word & 15;
    *second_part = word >> 4;
}

// The stores through both pointers disappear after inlining.
global u32 halves(u32 count) {
    u32 state = 1;
    for (u32 i = 0; i < count; i++) {
        state = state * 7 + mix(state & 31, i);
        u32 low = 0;
        u32 high = 0;
        split(&low, &high, table[i & 31]);
        state += low * 3 ^ high;
    }
    return state;
}

// A table jump computes its target in the selector's register.
global u32 decode(u32 selector, u32 scale) {
    u32 x;
    u32 y;
    switch (selector) {
        case 0: x = 152; y = 120; break;
        case 1: x = 166; y = 129; break;
        case 2: x = 128; y = 138; break;
        case 3: x = 49; y = 147; break;
        case 4: x = 255; y = 156; break;
        case 5: x = 39; y = 165; break;
        case 6: x = 248; y = 174; break;
        case 7: x = 91; y = 183; break;
        case 9: x = 77; y = 192; break;
        case 11: x = 201; y = 201; break;
        case 12: x = 5; y = 210; break;
        case 13: x = 63; y = 219; break;
        case 14: x = 140; y = 228; break;
        case 15: x = 17; y = 237; break;
        default: x = 0; y = 47;
    }
    return x * scale + y;
}

// The first test decides the second one on later trips.
global u32 twice(u32 a, u32 b) {
    for (u32 trip = 0; trip < 2 && a % 3 == 1; trip++) {
        if (!b) {
            table[trip] = mix(a, trip);
        }
        observed = trip;
    }
    return observed;
}

// The frame is set up in the last arm, behind one that leaves early.
global u32 framed_arm(u32 a, u32 b, u32 c) {
    if (a > 40) {
        observed = 0;
        return 98;
    }
    u32 kept = table[a & 31];
    u32 sum = table[b & 31] * c;
    if (sum & 7) return sum + kept;
    observed = mix(sum, kept);
    return sum ^ kept;
}

// Another value moves into the cell of the last argument.
global u32 passed(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 last) {
    u32 v0 = external(a), v1 = external(b), v2 = external(c), v3 = external(d);
    u32 v4 = external(e), v5 = external(f), v6 = external(v0), v7 = external(v1);
    u32 h = v0 + last;
    u32 w0 = external(h), w1 = external(v2), w2 = external(v3), w3 = external(v4);
    u32 w4 = external(w0), w5 = external(w1);
    h ^= v0 ^ v1 * 3 ^ v2 * 5 ^ v3 * 7 ^ v4 * 9 ^ v5 * 11 ^ v6 * 13 ^ v7 * 15;
    observed = h + 1;
    h ^= w0 * 17 ^ w1 * 19 ^ w2 * 21 ^ w3 * 23 ^ w4 * 25 ^ w5 * 27;
    return h;
}

// Only the caller of the whole function knows the argument here.
static inline u32 inner(u32 argument, u32 q) {
    u32 r = external(q);
    r += external(r);
    return r * 3;
}
global u32 outer(u32 a, u32 b) {
    u32 h = table[a & 31] + b;
    h += inner(a, h);
    return h + external(h);
}

struct Flag { u32 a; bool set; };
// Both returns run and one is chosen.
global u32 choose(struct Flag* p, u32 x, u32 y) {
    bool r;
    if (x & 1) r = 1;
    else if (y & 1) r = x > y;
    else r = 0;
    p->set = !r;
    if (!r) {
        return x + 1;
    } else {
        x += 7;
    }
    return x + (u32)p->set;
}

// The store to the variable moves to the arm that can read it.
[[noinline]] static u32 reached(u32 x, u32 y) {
    u32 local = x, u = y;
    u32* p = y & 2 ? &local : &table[y & 31];
    if (y & 4)
        *p ^= 9;
    return local * 3 + u;
}
global u32 reached_both(u32 a, u32 b) { return reached(a, b) + reached(b, a); }

// The product and the load leave the loop of the inlined function.
static inline u32 invariant(u32 n, u32 k) {
    u32 acc = 0;
    for (u32 i = 0; i != n; i++) {
        acc ^= table[(k * k) & 31] + i;
    }
    return acc;
}
global u32 hoisted(u32 n, u32 k) {
    observed = k;
    return invariant(n, k) + n;
}

// Only the low bits of the sums count, so the argument is not extended.
[[noinline]] static u32 masked(i16 small, u32 b, u32* p) {
    u32 partial = b + 879053632;
    partial = partial * 31 + (u32)small;
    partial = partial * 31 + b;
    partial = partial * 33 + p[0];
    return partial & 2047;
}
global u32 masked_one(u32 b, u32* p) { return masked((i16)(-1), b, p); }

// The argument is assigned in halves on a 32-bit target.
[[noinline]] static u32 halved(u32 a, u32 b, u32 c, u32 d, i64 wide) {
    u32 h = a * 31 + (u32)wide;
    wide = (i64)b - 5;
    h = h * 31 + (u32)wide;
    observed = h + 2;
    return h + c + d;
}
global u32 halved_both(u32 a, i64 b) { return halved(a, 7, a, 3, b) + halved(9, a, 4, 1, b + 1); }

// One shift takes the place of the two that make `wide >> 32`. It moves up
// into the statement before.
static u32 distance(u32 x, u32 y) { return x > y ? x - y : (y - x) * 3; }
global u32 spread(u32 a, u32 b, u32 c, u32 d) {
    u32 hash = 45;
    u32 v0 = b ^ (u32)141;
    u32 v2 = c + (u32)731;
    u32 v4 = table[(a + 6) & 15] ^ (u32)145;
    u64 wide = (u64)(a - (u32)606) << 20;
    u32 v6 = a - (u32)707;
    u64 v7 = (u64)(b + (u32)810) << 8;
    u32 v8 = b - (u32)972;
    for (u32 at = 0; at < 9; at++) {
        hash = distance(hash, at - (u32)(wide >> 9));
    }
    u32 v11 = table[10] - (u32)11;
    u32 v12 = b * (u32)645;
    hash = hash * 31 + v0;
    hash = hash * 31 + v2;
    hash = hash * 31 + v4;
    hash = hash * 31 + (u32)(wide >> 32);
    hash = hash * 31 + v6;
    hash = hash * 31 + (u32)(v7 >> 9);
    hash = hash * 31 + v8;
    hash = hash * 31 + v11;
    hash = hash * 31 + v12;
    hash = hash * 31 + d;
    return hash;
}
