// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Arrays of a variable length around calls that pass arguments and get
// results in memory. Every object keeps its bytes over each call, and the
// stack pointer returns to its place when a scope ends.
// test_entry returns zero, or the number of the first check that fails.

struct Big { u32 words[9]; };
struct Huge { u32 words[1300]; };
struct Cell [[aligned(16)]] { u32 low; u32 high; };
typedef u32 (*Ten)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

[[noinline, runtime_only]]
global u32 ten(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j) {
    return a + b * 2 + c * 3 + d * 5 + e * 7 + f * 11 + g * 13 + h * 17 + i * 19 + j * 23;
}

[[noinline, runtime_only]]
global u32 mixed(u8 a, u64 b, f64 c, struct Big d, i16 e, u64 f, f32 g, struct Cell h, u64 i) {
    return a + (u32)b * 3 + (u32)(b >> 32) + (u32)(i32)c * 5 + d.words[0] + d.words[8] * 7 + (u32)(i32)e * 11 +
           (u32)f * 13 + (u32)(f >> 32) + (u32)(i32)g + h.low * 17 + h.high * 19 + (u32)i + (u32)(i >> 32) * 29;
}

// An argument that needs more than the stack's alignment.
#ifdef __x86_64__
typedef u32 u32x8 [[vector_size(32)]];
[[noinline, runtime_only]]
global u32 ends_of(u32 a, u32x8 b, u32 c) { return a + b[0] + b[7] * 23 + c; }
static u32 lanes(u32 n, u32 round) {
    u32x8 b = 5;
    b[0] = n;
    b[7] = round;
    return ends_of(0, b, 0);
}
#else
static u32 lanes(u32 n, u32 round) { return n + round * 23; }
#endif

[[noinline, runtime_only]]
global struct Big make(u32 seed) {
    struct Big made;
    for (u32 i = 0; i < 9; ++i) made.words[i] = seed * (i + 1);
    return made;
}

[[noinline, runtime_only]]
global u32 ends(struct Huge huge, u32 more) { return huge.words[0] + huge.words[1299] * 3 + more; }

[[noinline, runtime_only]]
global void fill(u8 *p, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) p[i] = (u8)(seed + (u32)i * 7);
}

[[noinline, runtime_only]]
global bool kept(const u8 *p, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) if (p[i] != (u8)(seed + (u32)i * 7)) return 0;
    return 1;
}

[[noinline, runtime_only]]
global u32 nested(u32 n, Ten call) {
    u8 fixed[21];
    fill(fixed, 21, 1);
    u8 first[n];
    fill(first, n, 2);
    const uptr outside = $::stack_address();
    u32 sum = ten(n, 2, 3, 4, 5, 6, 7, 8, 9, n);
    for (u32 round = 0; round < 5; ++round) {
        [[aligned(64)]] stack u8 second[n * 2 + round];
        if ((uptr)second & 63) return 1;
        fill(second, n * 2 + round, 3);
        sum += call(sum, round, n, 1, 2, 3, 4, sum, 6, 7);
        if (round == 1) continue;
        struct Big big = make(n + round);
        u64 words[(n & 3) + 1];
        words[n & 3] = ((u64)sum << 32) | n;
        const struct Cell cell = { .low = n, .high = round };
        sum += mixed((u8)round, words[n & 3], 12.0, big, -3, words[n & 3] + 1, 5.0f32, cell, words[n & 3] - 1);
        sum += lanes(n, round);
        // An argument's own call shares the outgoing area.
        sum += ten(1, 2, 3, 4, ten(sum, 1, 1, 1, 1, 1, 1, 1, 1, round), 6, 7, 8, ten(9, 8, 7, 6, 5, 4, 3, 2, 1, sum), n);
        if (words[n & 3] >> 32 == 0 || (u32)words[n & 3] != n || big.words[8] != (n + round) * 9) return 2;
        if (!kept(second, n * 2 + round, 3) || !kept(first, n, 2) || !kept(fixed, 21, 1)) return 3;
        if (round == 3) break;
    }
    if ($::stack_address() != outside) return 4;
    if (!kept(first, n, 2) || !kept(fixed, 21, 1)) return 5;
    return sum;
}

// The outgoing area and the array both exceed a page.
[[noinline, runtime_only]]
global u32 pages(u32 n, struct Huge *huge) {
    u32 before[n];
    before[0] = 5;
    before[n - 1] = 7;
    huge->words[0] = n;
    huge->words[1299] = n + 1;
    u32 sum = ends(*huge, n);
    {
        u8 inner[n];
        fill(inner, n, 9);
        sum += ends(*huge, inner[1]);
        if (!kept(inner, n, 9)) return 1;
    }
    return before[0] == 5 && before[n - 1] == 7 ? sum : 2;
}

[[noinline, runtime_only]]
global u32 recurse(u32 depth, u32 total) {
    u8 local[depth * 3 + 1];
    fill(local, depth * 3 + 1, depth);
    if (!depth) return total + ten(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
    const u32 below = recurse(depth - 1, total + depth);
    return kept(local, depth * 3 + 1, depth) ? below + ten(depth, 0, 0, 0, 0, 0, 0, 0, 0, 1) : 0;
}

// More calls change the stack pointer no more often.
[[noinline, runtime_only]]
global u32 once(u32 n) {
    u8 local[n];
    fill(local, n, 1);
    return local[0];
}

[[noinline, runtime_only]]
global u32 often(u32 n) {
    u8 local[n];
    fill(local, n, 1);
    const u32 sum = ten(1, 2, 3, 4, 5, 6, 7, 8, 9, local[0]);
    fill(local, n, sum);
    return ten(sum, n, 3, 4, 5, 6, 7, 8, 9, local[0]) + ten(n, sum, 1, 1, 1, 1, 1, 1, 1, 1);
}

// Expected values, computed without variable-length arrays.
static u32 plain(u32 n) {
    u32 sum = n + 4 + 9 + 20 + 35 + 66 + 91 + 136 + 171 + n * 23;
    for (u32 round = 0; round < 4; ++round) {
        sum += sum + round * 2 + n * 3 + 5 + 14 + 33 + 52 + sum * 17 + 114 + 161;
        if (round == 1) continue;
        const u32 seed = n + round;
        sum += round + n * 3 + sum + 60 + seed + seed * 9 * 7 - 33 + (n + 1) * 13 + sum + 5 + n * 17 + round * 19 +
               (n - 1) + sum * 29;
        sum += n + round * 23;
        const u32 fifth = sum + 2 + 3 + 5 + 7 + 11 + 13 + 17 + 19 + round * 23;
        const u32 ninth = 9 + 16 + 21 + 30 + 35 + 44 + 39 + 34 + 19 + sum * 23;
        sum += 1 + 4 + 9 + 20 + fifth * 7 + 66 + 91 + 136 + ninth * 19 + n * 23;
    }
    return sum;
}

static struct Huge storage;

global u32 test_entry() {
    for (u32 n = 1; n < 40; n += 6) if (nested(n, &ten) != plain(n)) return n;
    for (u32 n = 2; n < 20000; n = n * 5 + 1) {
        const u32 sum = n + (n + 1) * 3 + n + n + (n + 1) * 3 + 16;
        if (pages(n, &storage) != sum) return 50;
    }
    u32 expected = 21 + 1 + 4 + 9 + 20 + 35 + 66 + 91 + 136 + 171 + 230;
    for (u32 depth = 1; depth < 7; ++depth) expected += depth + 23;
    if (recurse(6, 0) != expected) return 60;
    if (once(77) != 1 || often(3) != 3315) return 61;
    return 0;
}

global u32 test_main() { return test_entry(); }
