// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A table's address that a loop of calls reads a few times per pass and a
// straight tail after it, such as complete peeling makes of a loop, reads
// many times. Optimizing for speed, by the frequencies of its uses, it
// stays in its frame home across the loop's calls instead of a register
// that each call clobbers; for size, by their instructions, the register's
// saves and restores around the calls take less than a reload at each use
// of the tail. call_split.cmake checks both. The loop's values and the
// tail's sums are checked at runtime. test_main returns 0, or the number of
// the failed check.

volatile u32 zero = 0u32;

struct cell {
    u32 value;
    u32 weight;
};

static struct cell cells[16];

[[noinline]] static u32 step(in u32 x) { return x * 3u32 + 1u32; }
[[noinline]] static u32 mix(in u32 x, in u32 y) { return (x ^ y) + (x >> 3); }
[[noinline]] static u32 fold(in u32 x) { return x - (x >> 5); }

[[noinline]] static u32 run(in u32 passes, in u32 seed) {
    for (u32 k = 0u32; k < 16u32; ++k) {
        cells[k].value = seed + k * 7u32;
        cells[k].weight = k + 1u32;
    }
    u32 hash = seed;
    u32 count = 0u32;
    u32 total = 0u32;
    u32 carry = 1u32;
    // More values live across the loop's calls than calls preserve.
    u32 s0 = seed;
    u32 s1 = seed ^ 1u32;
    u32 s2 = seed ^ 2u32;
    u32 s3 = seed ^ 3u32;
    u32 s4 = seed ^ 4u32;
    u32 s5 = seed ^ 5u32;
    u32 s6 = seed ^ 6u32;
    for (u32 n = 0u32; n < passes; ++n) {
        struct cell *c = &cells[n & 15u32];
        const u32 a = step(c->value);
        const u32 b = mix(a, hash);
        const u32 d = fold(b + carry);
        c->value = d;
        hash = mix(hash, d) + count;
        count = count + (d & 1u32);
        total = total + c->weight;
        carry = step(carry) & 255u32;
        s0 = s0 * 3u32 + d;
        s1 = s1 * 5u32 + a;
        s2 = s2 * 7u32 + b;
        s3 = s3 * 9u32 + hash;
        s4 = s4 * 11u32 + carry;
        s5 = s5 * 13u32 + count;
        s6 = s6 * 15u32 + total;
    }
    // The straight tail: many uses of the table's address, once.
    hash = hash * 31u32 + cells[0].value;
    hash = hash * 31u32 + cells[0].weight;
    hash = hash * 31u32 + cells[1].value;
    hash = hash * 31u32 + cells[1].weight;
    hash = hash * 31u32 + cells[2].value;
    hash = hash * 31u32 + cells[2].weight;
    if ((seed & 256u32) != 0u32) {
        hash ^= cells[5].value;
        cells[2].weight = hash;
    }
    hash = hash * 31u32 + cells[3].value;
    hash = hash * 31u32 + cells[3].weight;
    hash = hash * 31u32 + cells[4].value;
    hash = hash * 31u32 + cells[4].weight;
    hash = hash * 31u32 + cells[5].value;
    hash = hash * 31u32 + cells[5].weight;
    hash = hash * 31u32 + cells[6].value;
    hash = hash * 31u32 + cells[6].weight;
    if ((passes & 16u32) != 0u32) {
        hash = mix(hash, cells[5].weight);
    }
    hash = hash * 31u32 + cells[7].value;
    hash = hash * 31u32 + cells[7].weight;
    hash = hash * 31u32 + cells[8].value;
    hash = hash * 31u32 + cells[8].weight;
    hash = hash * 31u32 + cells[9].value;
    hash = hash * 31u32 + cells[9].weight;
    hash = hash * 31u32 + cells[10].value;
    hash = hash * 31u32 + cells[10].weight;
    hash = hash * 31u32 + cells[11].value;
    hash = hash * 31u32 + cells[11].weight;
    hash = hash * 31u32 + cells[12].value;
    hash = hash * 31u32 + cells[12].weight;
    hash = hash * 31u32 + cells[13].value;
    hash = hash * 31u32 + cells[13].weight;
    hash = hash * 31u32 + cells[14].value;
    hash = hash * 31u32 + cells[14].weight;
    hash = hash * 31u32 + cells[15].value;
    hash = hash * 31u32 + cells[15].weight;
    return hash ^ (count << 24) ^ total ^ s0 ^ s1 ^ s2 ^ s3 ^ s4 ^ s5 ^ s6;
}

// The private call leaves enough volatile colors to keep this two-word
// multiplication constant live around the loop.
[[noinline, runtime_only]] static u32 run_hash(in u32 trips, in u32 hash) {
    for (u32 i = 0u32; i < trips; ++i) {
        hash = step(hash + i) * 0xa5c19b73u32;
    }
    return hash;
}

global u32 test_main() {
    const u32 z = zero;
    // Computed independently of Cross.
    if (run(100u32 + z, 12345u32) != 0x2920a65au32) return 1u32;
    if (run(1u32 + z, 7u32) != 0xb2cda204u32) return 2u32;
    if (run(0u32 + z, 0u32) != 0xaa7ef047u32) return 3u32;
    if (run(19u32 + z, 295u32) != 0x8934911cu32) return 4u32;
    if (run_hash(z, 0xfeed1234u32) != 0xfeed1234u32) return 5u32;
    if (run_hash(z + 1u32, 0xfeed1234u32) != 0x88eb9787u32) return 6u32;
    if (run_hash(z + 13u32, 0xfeed1234u32) != 0x66d5b709u32) return 7u32;
    return 0u32;
}
