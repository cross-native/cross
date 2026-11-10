// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values in frame homes and the code around them: a scan of byte keys in
// records whose key list starts at a constant offset, which tests each key
// against a cell's key, a level that must be positive, a bitmap, and a
// table of points, calls for some keys, and may move to another record;
// loops with calls that a goto skips or leaves, after which values from
// before them merge at a label, in integer and in floating registers; and
// branches on the falsity of comparisons. home_copies_failures returns the
// number of wrong results, which test_entry returns; AArch64 calls it
// through test_main. It runs with -fno-eval-calls, and the expected values
// come from an independent C reference.

global u32 probe_calls = 0u32;

// Another definition may replace a weak one, so calls of probe and weigh
// change every register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 probe(in u32 key, in u32 value) {
    probe_calls += 1u32;
    return key * 5u32 ^ value;
}

[[noinline, runtime_only, weak]]
global f32 weigh(in f32 value, in u32 key) {
    probe_calls += 1u32;
    return value * 0.5f32 + (f32)(key & 3u32);
}

struct shelf {
    u32 head[8];
    u32 count;
    u8 keys[20];
};

global struct shelf shelves[2] = {
    {{1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32}, 18u32,
     {4u8, 11u8, 40u8, 4u8, 33u8, 7u8, 58u8, 4u8, 21u8, 9u8,
      62u8, 2u8, 35u8, 4u8, 13u8, 44u8, 27u8, 5u8, 0u8, 0u8}},
    {{9u32, 10u32, 11u32, 12u32, 13u32, 14u32, 15u32, 16u32}, 12u32,
     {3u8, 4u8, 50u8, 17u8, 4u8, 38u8, 1u8, 60u8, 22u8, 4u8,
      31u8, 46u8, 0u8, 0u8, 0u8, 0u8, 0u8, 0u8, 0u8, 0u8}}};

global u32 marks[2] = {0x24420810u32, 0x81008402u32};

global f32 spots[256];

global i32 levels[2] = {3, 0};

global u32 items[12] = {3u32, 17u32, 4u32, 250u32, 8u32, 9u32, 100u32, 12u32, 77u32, 5u32, 16u32, 31u32};

// The keys of a shelf that differ from a cell's, while a level is
// positive, against a bitmap and a table of points; values from before the
// loop cross its calls.
[[noinline, runtime_only]]
global u32 scanned(in struct shelf *shelf, in u32 cell, in const i32 *level,
                   in u32 seed) {
    u32 a = probe(seed, 1u32);
    u32 b = probe(seed, 2u32);
    u32 c = probe(seed, 3u32);
    u32 d = probe(seed, 4u32);
    u32 e = probe(seed, 5u32);
    u32 f = probe(seed, 6u32);
    u32 g = probe(seed, 7u32);
    u32 h = probe(seed, 8u32);
    u32 hits = 0u32;
    for (u32 t = 0u32; t < shelf->count; ++t) {
        const u32 k = shelf->keys[t];
        if (k == cell) continue;
        if (!(*level > 0)) continue;
        if ((marks[k >> 5] & (0x80000000u32 >> (k & 31u32))) != 0u32) {
            hits = hits + probe(k, t + a) + k * c;
            continue;
        }
        if (spots[k * 4u32] < spots[k * 4u32 + 1u32]) hits = hits ^ (k << 3);
        hits = hits + k * 3u32 + (k ^ d);
        if (k == 9u32 && shelf != &shelves[1]) {
            shelf = &shelves[1];
            t = 0u32;
        }
    }
    return hits ^ (a + b * 3u32 + c * 5u32 + d * 7u32 + e * 11u32 +
                   f * 13u32 + g * 17u32 + h * 19u32);
}

// A loop with calls that a goto skips or leaves: the values from before it
// reach the label from both.
[[noinline, runtime_only]]
global u32 merged(in const u32 *list, in u32 count, in u32 seed) {
    u32 a = probe(seed, 51u32);
    u32 b = probe(seed, 52u32);
    u32 c = probe(seed, 53u32);
    u32 d = probe(seed, 54u32);
    u32 e = probe(seed, 55u32);
    u32 f = probe(seed, 56u32);
    u32 g = probe(seed, 57u32);
    u32 h = probe(seed, 58u32);
    u32 found = seed;
    u32 k = 0u32;
    if (count == 0u32) goto done;
    for (; k < count; ++k) {
        found = found + probe(list[k], found);
        if ((found & 15u32) == 9u32) goto done;
    }
    found = found ^ 0x3c3cu32;
done:
    return (a + b * 3u32 + c * 5u32 + d * 7u32) ^ (e + f * 9u32 + g * 11u32 + h * 13u32) ^
           (found + k);
}

// The same with floating values.
[[noinline, runtime_only]]
global f32 weighed(in const u32 *list, in u32 count, in u32 seed) {
    f32 a = weigh(1.0f32, seed);
    f32 b = weigh(2.0f32, seed + 1u32);
    f32 c = weigh(3.0f32, seed + 2u32);
    f32 d = weigh(4.0f32, seed + 3u32);
    f32 e = weigh(5.0f32, seed + 4u32);
    f32 f = weigh(6.0f32, seed + 5u32);
    f32 g = weigh(7.0f32, seed + 6u32);
    f32 h = weigh(8.0f32, seed + 7u32);
    f32 total = 0.5f32;
    u32 k = 0u32;
    if (count == 0u32) goto done;
    for (; k < count; ++k) {
        total = total + weigh(total, list[k]);
        if (total > 1000.0f32) goto done;
    }
    total = total * 0.5f32;
done:
    return a + b * 2.0f32 + c * 4.0f32 + d * 8.0f32 + e + f * 2.0f32 + g * 4.0f32 +
           h * 8.0f32 + total + (f32)k;
}

global i32 samples[10] = {0, 7, -3, 100, 32768, -4019, 5, -1, 120, 32767};

// Branches on the falsity of comparisons with zero, with immediates that a
// branch or SLTI takes and with ones that it does not, and with registers.
[[noinline, runtime_only]]
global u32 screened(in const i32 *values, in u32 count, in i32 bound) {
    u32 score = 0u32;
    for (u32 k = 0u32; k < count; ++k) {
        const i32 v = values[k];
        if (!(v > 0)) score += 1u32;
        if (!((u32)v == 0xfffff04du32)) score += 2u32;
        if (!(v != 7)) score += 4u32;
        if (!(v < bound)) score += 8u32;
        if (!((u32)v >= 100u32)) score += 16u32;
        if (!(v <= -3)) score += 32u32;
        if (!(v == 0)) score += 64u32;
        if (!(v > 32767)) score += 128u32;
        score = score * 3u32;
    }
    return score;
}

global u32 home_copies_failures() {
    for (u32 i = 0u32; i < 256u32; ++i) spots[i] = (f32)((i * 37u32) % 11u32) * 0.5f32;
    const u32 calls = probe_calls;
    u32 failed = 0u32;
    if (scanned(&shelves[0], 4u32, &levels[0], 7u32) != 0x0000139fu32) failed += 1u32;
    if (scanned(&shelves[1], 50u32, &levels[0], 2u32) != 0x00000770u32) failed += 1u32;
    if (scanned(&shelves[0], 4u32, &levels[1], 3u32) != 0x000002aeu32) failed += 1u32;
    if (merged(items, 12u32, 5u32) != 0x000006c2u32) failed += 1u32;
    if (merged(items, 0u32, 6u32) != 0x0000079cu32) failed += 1u32;
    if (merged(items, 3u32, 7u32) != 0x00000256u32) failed += 1u32;
    if (weighed(items, 12u32, 3u32) != 363.652161f32) failed += 1u32;
    if (weighed(items, 0u32, 9u32) != 113.5f32) failed += 1u32;
    if (weighed(items, 5u32, 1u32) != 130.679688f32) failed += 1u32;
    if (probe_calls - calls != 98u32) failed += 1u32;
    if (screened(samples, 10u32, 50) != 0x0108d386u32) failed += 1u32;
    if (screened(&samples[3], 5u32, -100) != 0x00011f8eu32) failed += 1u32;
    return failed;
}

global u32 test_entry() {
    return home_copies_failures();
}

global u32 test_main() { return test_entry(); }
