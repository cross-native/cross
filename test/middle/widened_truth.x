// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Truth values that helpers build with &&, ||, and ! and return as i32, u8,
// or bool keep their meaning where callers test them: in loops, branches,
// selects, and comparisons with constants, when a helper returns from
// several places, when the caller also stores the result, when an operand
// is a call, a volatile read, or an operation that a false left operand
// keeps from trapping, and when the taken side reads the truth.
// Comparisons of extended integers with constants, also with constants
// that no value extends to, and tests of narrow values that a wrap leaves
// zero must agree as well. test_entry returns zero when each checksum
// matches the one an independent C version of the functions computes, or
// the number of the first that differs. It runs with -fno-eval-calls, so
// that the calls run.

struct Node { i32 key; f32 weight; i32 next; };

global struct Node nodes[8];
global i32 trail[16];
global u32 calls;
global volatile u32 gate;

static u32 mix(in u32 sum, in u32 value) { return sum * 31u32 + value; }

[[noinline]] global f32 ratio(in f32 a, in f32 b) { return a / b; }

// Whether a node comes before a key and a limit, as each result type.
static i32 before_i32(in struct Node *n, in i32 key, in f32 limit) {
    return n->key < key || (n->key == key && limit <= n->weight);
}
static u8 before_u8(in struct Node *n, in i32 key, in f32 limit) {
    return n->key < key || (n->key == key && limit <= n->weight);
}
static bool before_bool(in struct Node *n, in i32 key, in f32 limit) {
    return n->key < key || (n->key == key && limit <= n->weight);
}
static i32 before_returns(in struct Node *n, in i32 key, in f32 limit) {
    if (n->key < key) return 1;
    if (n->key != key) return 0;
    return limit <= n->weight;
}

// Each follows the list from AT while its nodes come before the key and
// the limit, as an insertion does, and returns where it stops.
[[noinline]] global i32 walk_i32(in i32 at, in i32 key, in f32 limit) {
    i32 node = at;
    while (node >= 0) {
        if (!before_i32(&nodes[node], key, limit)) break;
        node = nodes[node].next;
    }
    return node;
}

[[noinline]] global i32 walk_u8(in i32 at, in i32 key, in f32 limit) {
    i32 node = at;
    while (node >= 0 && before_u8(&nodes[node], key, limit) != 0u8) {
        node = nodes[node].next;
    }
    return node;
}

[[noinline]] global i32 walk_bool(in i32 at, in i32 key, in f32 limit) {
    i32 node = at;
    while (node >= 0) {
        if (!before_bool(&nodes[node], key, limit)) return node;
        node = nodes[node].next;
    }
    return -1;
}

[[noinline]] global i32 walk_returns(in i32 at, in i32 key, in f32 limit) {
    i32 node = at;
    while (node >= 0) {
        if (before_returns(&nodes[node], key, limit) == 0) break;
        node = nodes[node].next;
    }
    return node;
}

// The walk that also records each result.
[[noinline]] global i32 walk_recorded(in i32 at, in i32 key, in f32 limit) {
    i32 node = at;
    i32 steps = 0;
    while (node >= 0) {
        const i32 result = before_i32(&nodes[node], key, limit);
        trail[steps] = result;
        ++steps;
        if (result == 0) break;
        node = nodes[node].next;
    }
    return node * 16 + steps;
}

[[noinline]] global u32 recorded_byte(in bool predicate, in u8 byte,
                                     in u32 *out_) {
    u8 result = 1u8;
    if (!predicate) result = (u8)(byte + 1u8);
    *out_ = (u32)result;
    return result == 0u8 ? 9u32 : 7u32;
}

// Selects on the results and their comparisons with constants.
[[noinline]] global i32 tally(in i32 key, in f32 limit) {
    i32 total = 0;
    for (i32 i = 0; i < 8; ++i) {
        total = total * 3 + (before_i32(&nodes[i], key, limit) ? 2 : 1);
        total += before_u8(&nodes[i], key, limit) == 1u8 ? 5 : 0;
        total += !before_bool(&nodes[i], key, limit) ? 7 : 0;
        total += before_returns(&nodes[i], key, limit) != 0 ? 11 : 0;
    }
    return total;
}

// A call in the right operand runs exactly when the left one does not
// decide.
[[noinline]] global bool noted(in i32 value) {
    ++calls;
    return (value & 3) == 1;
}
static i32 either(in i32 a, in i32 b) { return a > b || noted(a - b); }
static u8 both(in i32 a, in i32 b) { return a < b && noted(b - a); }

[[noinline]] global u32 short_circuit(in i32 limit) {
    calls = 0u32;
    u32 sum = 0u32;
    for (i32 a = 0; a < limit; ++a) {
        for (i32 b = 0; b < 5; ++b) {
            if (either(a, b)) sum = mix(sum, (u32)(a * 5 + b));
            if (!both(a, b)) sum = mix(sum, 1u32);
        }
    }
    return mix(sum, calls);
}

// A volatile read in the right operand.
static i32 opened(in i32 a) { return a > 2 && gate != 0u32; }

[[noinline]] global u32 gated(in u32 value) {
    gate = value;
    u32 sum = 0u32;
    for (i32 a = 0; a < 6; ++a) {
        if (opened(a)) sum = mix(sum, (u32)a);
        else sum = mix(sum, 100u32);
    }
    return sum;
}

// Operations that a false left operand keeps from trapping: a division by
// zero and a read through a null pointer.
static i32 divides(in i32 n, in i32 d) { return d != 0 && n / d > 2; }
static bool reaches(in struct Node *n, in i32 key) {
    return n == (struct Node *)0 || n->key >= key;
}

[[noinline]] global u32 guarded(in i32 d, in struct Node *n) {
    u32 sum = 0u32;
    for (i32 k = -4; k < 12; ++k) {
        if (divides(k, d)) sum = mix(sum, (u32)k);
        if (!reaches(n, k)) sum = mix(sum, 7u32);
    }
    return sum;
}

// A result that a call returns.
[[noinline]] global u8 flag(in i32 x) { return x > 3 && x != 6; }

// A branch on a truth that the taken side also reads.
[[noinline]] global i32 kept(in i32 a, in i32 b, in i32 c, in i32 d, in bool *seen) {
    bool r = a < b || c == d;
    if (r) {
        *seen = r;
        return 7;
    }
    return 9;
}

// Tests of extended integers against constants, of a byte that a wrap
// leaves zero, and of bools against constants they do and do not take.
[[noinline]] global u32 extended(in u8 a, in u8 b, in i8 c, in i16 h, in u32 w,
                                 in bool d) {
    const u8 s = (u8)(a + b);
    u32 bits = 0u32;
    if (!s) bits |= 0x1u32;
    if ((i32)s == 0) bits |= 0x2u32;
    if ((i32)s != 0) bits |= 0x4u32;
    if ((i32)s == 256) bits |= 0x8u32;
    if ((u32)c == 0xffffffffu32) bits |= 0x10u32;
    if ((i32)c == 255) bits |= 0x20u32;
    if ((i32)c == -128) bits |= 0x40u32;
    if (!(i32)c) bits |= 0x80u32;
    if ((i64)h == -1i64) bits |= 0x100u32;
    if ((i32)h == 0) bits |= 0x200u32;
    if ((u64)w != 0u64) bits |= 0x400u32;
    if ((i64)w == 0x100000000i64) bits |= 0x800u32;
    if ((i32)d == 2) bits |= 0x1000u32;
    if ((u8)d != 1u8) bits |= 0x2000u32;
    if (!!d) bits |= 0x4000u32;
    if ((i32)d == 1) bits |= 0x8000u32;
    if (!flag((i32)a)) bits |= 0x10000u32;
    if ((i32)flag((i32)b) == 1) bits |= 0x20000u32;
    return bits;
}

global u32 test_entry() {
    const i32 keys[8] = {1, 3, 3, 3, 5, 8, 8, 9};
    const f32 weights[8] = {0.5f32, 1.0f32, 2.0f32, 0.0f32, 0.0f32, -1.0f32,
                            4.0f32, 2.5f32};
    for (i32 i = 0; i < 8; ++i) {
        nodes[i].key = keys[i];
        nodes[i].weight = weights[i];
        nodes[i].next = i == 7 ? -1 : i + 1;
    }
    const f32 nan = ratio(0.0f32, 0.0f32);
    nodes[3].weight = nan;
    f32 limits[6] = {-2.0f32, 0.5f32, 1.0f32, 2.0f32, 3.0f32, 0.0f32};
    limits[5] = nan;
    const i32 starts[4] = {0, 2, 5, -1};
    u32 sums[6] = {0u32, 0u32, 0u32, 0u32, 0u32, 0u32};
    for (i32 s = 0; s < 4; ++s) {
        for (i32 key = 0; key < 11; ++key) {
            for (i32 l = 0; l < 6; ++l) {
                const i32 at = starts[s];
                const f32 limit = limits[l];
                sums[0] = mix(sums[0], (u32)walk_i32(at, key, limit));
                sums[1] = mix(sums[1], (u32)walk_u8(at, key, limit));
                sums[2] = mix(sums[2], (u32)walk_bool(at, key, limit));
                sums[3] = mix(sums[3], (u32)walk_returns(at, key, limit));
                sums[4] = mix(sums[4], (u32)walk_recorded(at, key, limit));
                for (i32 t = 0; t < 8; ++t) sums[4] = mix(sums[4], (u32)trail[t]);
                if (s == 0) sums[5] = mix(sums[5], (u32)tally(key, limit));
            }
        }
    }
    const u32 expected[6] = {159004054u32, 159004054u32, 159004054u32,
                             159004054u32, 1735004022u32, 2707378304u32};
    for (i32 i = 0; i < 6; ++i) {
        if (sums[i] != expected[i]) return (u32)(i + 1);
    }
    if (short_circuit(7) != 1818797901u32) return 7u32;
    if (mix(gated(0u32), gated(5u32)) != 177682400u32) return 8u32;
    u32 sum = 0u32;
    for (i32 d = -2; d < 3; ++d) {
        sum = mix(sum, guarded(d, (struct Node *)0));
        sum = mix(sum, guarded(d, &nodes[4]));
    }
    if (sum != 2793234216u32) return 9u32;
    const u8 bytes[5] = {0u8, 1u8, 7u8, 128u8, 255u8};
    const i8 signs[4] = {0i8, -1i8, -127i8 - 1i8, 127i8};
    const i16 halves[3] = {0i16, -1i16, 300i16};
    const u32 words[3] = {0u32, 1u32, 0xffffffffu32};
    sum = 0u32;
    for (i32 i = 0; i < 5; ++i) {
        for (i32 j = 0; j < 5; ++j) {
            for (i32 k = 0; k < 4; ++k) {
                sum = mix(sum, extended(bytes[i], bytes[j], signs[k], halves[(i + k) % 3],
                                        words[(j + k) % 3], (k & 1) != 0));
            }
        }
    }
    if (sum != 515418576u32) return 10u32;
    sum = 0u32;
    for (i32 a = 0; a < 3; ++a) {
        for (i32 c = 0; c < 3; ++c) {
            bool seen = (bool)0;
            sum = mix(sum, (u32)kept(a, 1, c, 2, &seen));
            sum = mix(sum, (u32)seen);
        }
    }
    if (sum != 1213532062u32) return 11u32;
    u32 stored;
    if (recorded_byte((bool)0, 255u8, &stored) != 9u32 || stored != 0u32 ||
        recorded_byte((bool)1, 255u8, &stored) != 7u32 || stored != 1u32 ||
        recorded_byte((bool)0, 250u8, &stored) != 7u32 || stored != 251u32) {
        return 12u32;
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
