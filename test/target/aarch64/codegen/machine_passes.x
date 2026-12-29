// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The Machine IR passes around register allocation: a quotient and
// remainder that share their division, field accesses that share their
// record's address, constants that leave their loop, copies and dead
// values that selection leaves, pointer increments that loads and stores
// perform after their access, and values that rotate through a loop's PHIs
// without an exchange on its back edge. test_main returns 0, or the number
// of the failed check.

volatile u64 zero = 0u64;

[[noinline]] static u32 divide_both(in u32 a, in u32 b) {
    // A single shifted add leaves the selected constant dead.
    return (a / b) * 9u32 + a % b;
}

[[noinline]] static i64 divide_signed(in i64 a, in i64 b) {
    return (a / b) ^ (a % b);
}

struct item {
    u16 depth;
    u8 layer;
    u8 flags;
    u16 id;
    i16 x;
};

static struct item items[8];

[[noinline]] static u32 touch(in u32 k, in u32 r) {
    struct item *d = &items[k];
    d->depth = (u16)(d->depth + (r & 63u32));
    d->x = (i16)(d->x + 1i16);
    return (u32)d->depth + (u32)d->id;
}

static u32 table[64];

[[noinline]] static u32 fill(in u32 seed) {
    u32 s = seed;
    for (u32 k = 0u32; k < 64u32; ++k) {
        s = s * 1664525u32 + 1013904223u32;
        table[k] = s;
    }
    return s;
}

[[noinline]] static void copy_words(in u32 *target, in const u32 *source, in u32 count) {
    u32 left = count;
    u32 *to = target;
    const u32 *from = source;
    while (left != 0u32) {
        *to = *from;
        ++to;
        ++from;
        --left;
    }
}

[[noinline]] static u64 sum_bytes(in const u8 *first, in const u8 *end) {
    u64 sum = 0u64;
    const u8 *at = first;
    while (at != end) {
        sum = sum + *at;
        ++at;
    }
    return sum;
}

[[noinline]] static u32 rotate_hash(in const u16 *items, in u32 count) {
    u32 a = 0u32;
    u32 b = 1u32;
    u32 c = 2u32;
    u32 hash = 0u32;
    for (u32 i = 0u32; i < count; ++i) {
        const u32 next = (u32)items[i];
        hash = hash * 31u32 + a;
        a = b;
        b = c;
        c = next;
    }
    return hash + a + b + c;
}

global u32 test_main() {
    const u64 z = zero;
    const u32 z32 = (u32)z;
    if (divide_both(12345u32 + z32, 100u32 + z32) != 1152u32) return 1u32;
    if (divide_signed(-1001i64 + (i64)z, 10i64 + (i64)z) != ((-100i64) ^ (-1i64))) return 2u32;
    for (u32 k = 0u32; k < 8u32; ++k) {
        items[k].depth = (u16)(k * 10u32);
        items[k].id = (u16)k;
        items[k].x = (i16)k;
    }
    if (touch(3u32 + z32, 0x45u32) != 30u32 + 5u32 + 3u32 || items[3].x != 4i16) return 3u32;
    const u32 last = fill(1u32 + z32);
    if (table[0] != 1u32 * 1664525u32 + 1013904223u32 || table[63] != last) return 4u32;
    u32 words[6] = {0u32, 0u32, 0u32, 0u32, 0u32, 0u32};
    copy_words(&words[1], &table[0], 4u32 + z32);
    if (words[0] != 0u32 || words[1] != table[0] || words[4] != table[3] || words[5] != 0u32) return 5u32;
    u8 bytes[5] = {1u8, 2u8, 3u8, 250u8, 9u8};
    if (sum_bytes(&bytes[0], &bytes[4]) != 256u64 || sum_bytes(&bytes[2], &bytes[2]) != 0u64) return 6u32;
    u16 halves[5] = {5u16, 7u16, 11u16, 13u16, 17u16};
    // The hash is 33 after three items and 31875 after five.
    if (rotate_hash(&halves[0], 3u32 + z32) != 33u32 + 5u32 + 7u32 + 11u32) return 7u32;
    if (rotate_hash(&halves[0], 5u32 + z32) != 31875u32 + 11u32 + 13u32 + 17u32) return 8u32;
    return 0u32;
}
