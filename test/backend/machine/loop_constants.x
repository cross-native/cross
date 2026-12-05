// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A loop constant that leaves a loop whose call is rare, record fields that
// share one high address part, a comparison that two branches read, and
// byte loops that count with a pointer. test_entry returns zero when every
// result matches the reference values, which were computed independently,
// and AArch64 calls it through test_main.

[[noinline]] global i32 rare(in i32 x) { return x * 3 + 1; }

// The -1 that each pass compares with leaves the loop although it calls.
global i32 cold_calls(in const i32 *keys, in u32 n) {
    i32 sum = 0;
    for (u32 i = 0u32; i < n; ++i) {
        i32 k = keys[i];
        if (k == -1) continue;
        if (k > 1000) sum += rare(k);
        else sum += k;
    }
    return sum;
}

// Each field lies within the record's alignment, so one high part serves
// them all through the index.
struct rec [[aligned(16)]] { u32 x; u32 y; u32 z; u32 w; };
global struct rec recs[16];

global u32 rec_fields(in u32 i) {
    struct rec *r = &recs[i & 15u32];
    r->w = r->x * 3u32 + r->y;
    return r->z ^ r->w;
}

global u32 rec_sum(in const u8 *ids, in u32 n) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 k = ids[i];
        s += recs[k].x * 3u32 + recs[k].y + (recs[k].z ^ recs[k].w);
    }
    return s;
}

// A rare path that reads the fields keeps the whole address in the part of
// the split function that forms it: a high part there would have no low
// part to pair with in its section.
[[noinline, runtime_only]]
global u32 rare_fields(in const u32 *v, in u32 n, in u32 i) {
    struct rec *r = &recs[i & 15u32];
    u32 s = 0u32;
    for (u32 k = 0u32; k < n; ++k) {
        if (v[k] == 1000u32) {
            s += r->x + r->y + r->z;
        } else {
            s += v[k];
        }
    }
    return s;
}

// Fields beyond the record's alignment share the whole address instead.
struct wide { u32 a; u32 pad[20]; u32 b; };
global struct wide wides[4];

global u32 wide_sum(in u32 k) { return wides[k].a + wides[k].b * 2u32; }

global u32 side;
[[noinline]] global void touch(in u32 x) { side += x; }

// Both branches test x == y.
global u32 two_tests(in u32 x, in u32 y) {
    u32 r = 7u32;
    if (x == y) r = 5u32;
    touch(r);
    if (x == y) r += 9u32;
    return r;
}

global u32 byte_sum(in const u8 *b, in i32 n) {
    u32 s = 0u32;
    for (i32 k = 0; k < n; ++k) s += (u32)b[k] * 3u32;
    return s;
}

global u32 table16[16];

global u32 byte_lookup(in const u8 *idx, in i32 n) {
    u32 s = 0u32;
    for (i32 k = 0; k < n; ++k) s += table16[idx[k]];
    return s;
}

global i32 keys[12] = {5, -1, 2000, 7, -1, 1500, 3, 999, 1001, -1, 0, 42};
global u8 ids[12] = {3u8, 0u8, 15u8, 7u8, 7u8, 2u8, 9u8, 11u8, 4u8, 1u8, 14u8, 6u8};
global u32 rare_values[4] = {5u32, 1000u32, 7u32, 9u32};
global u8 bytes[50];
global u8 indices[30];

// Equal literals after the call have very different placement costs depending
// on how often the update runs.
[[noinline, weak]] global u32 observe(in u32 x) { return x + 1u32; }

global void rare_updates(in u32 *words, in f32 *scales, in u32 count) {
    for (u32 i = 0u32; i < count; ++i) {
        u32 x = observe(words[i]);
        if ($::expect((x & 15u32) == 9u32, 0)) {
            words[i] = x ^ 0x12345678u32;
            scales[i] *= 0.125f32;
        }
    }
}

global void frequent_updates(in u32 *words, in f32 *scales, in u32 count) {
    for (u32 i = 0u32; i < count; ++i) {
        u32 x = observe(words[i]);
        words[i] = x ^ 0x12345678u32;
        scales[i] *= 0.125f32;
    }
}

global u32 test_entry() {
    u32 words[3] = {7u32, 24u32, 3u32};
    f32 scales[3] = {8.0f32, 32.0f32, 64.0f32};
    rare_updates(words, scales, 3u32);
    if (words[0] != 7u32 || words[1] != (25u32 ^ 0x12345678u32) ||
        words[2] != 3u32 || scales[0] != 8.0f32 || scales[1] != 4.0f32 ||
        scales[2] != 64.0f32) return 16u32;
    frequent_updates(words, scales, 3u32);
    if (words[0] != (8u32 ^ 0x12345678u32) ||
        words[1] != (((25u32 ^ 0x12345678u32) + 1u32) ^ 0x12345678u32) ||
        words[2] != (4u32 ^ 0x12345678u32) || scales[0] != 1.0f32 ||
        scales[1] != 0.5f32 || scales[2] != 8.0f32) return 17u32;

    for (u32 i = 0u32; i < 16u32; ++i) {
        recs[i].x = i * 7u32 + 1u32;
        recs[i].y = i * 11u32 + 2u32;
        recs[i].z = i * 13u32 + 3u32;
        recs[i].w = i * 17u32 + 4u32;
        table16[i] = i * 1000003u32 + 77u32;
    }
    for (u32 i = 0u32; i < 4u32; ++i) {
        wides[i].a = i + 1u32;
        wides[i].b = i * 100u32;
    }
    for (u32 i = 0u32; i < 50u32; ++i) bytes[i] = (u8)(i * 37u32 + 11u32);
    for (u32 i = 0u32; i < 30u32; ++i) indices[i] = (u8)((i * 5u32 + 3u32) % 16u32);

    if ($::runtime(cold_calls(keys, 12u32)) != 14562) return 1u32;
    if ($::runtime(cold_calls(keys, 5u32)) != 6013) return 2u32;
    if ($::runtime(cold_calls(keys, 0u32)) != 0) return 3u32;
    if ($::runtime(rec_sum(ids, 12u32)) != 3750u32) return 4u32;
    if ($::runtime(rec_sum(ids, 1u32)) != 130u32) return 5u32;
    if ($::runtime(rare_fields(rare_values, 4u32, 3u32)) != 120u32) return 6u32;
    if ($::runtime(rec_fields(18u32)) != 88u32 || recs[2].w != 69u32) return 7u32;
    if ($::runtime(wide_sum(2u32)) != 403u32) return 8u32;
    side = 0u32;
    if ($::runtime(two_tests(4u32, 4u32)) != 14u32 || side != 5u32) return 9u32;
    if ($::runtime(two_tests(4u32, 5u32)) != 7u32 || side != 12u32) return 10u32;
    if ($::runtime(byte_sum(bytes, 50)) != 19353u32) return 11u32;
    if ($::runtime(byte_sum(bytes, 1)) != 33u32) return 12u32;
    if ($::runtime(byte_sum(bytes, 0)) != 0u32) return 13u32;
    if ($::runtime(byte_sum(bytes, -3)) != 0u32) return 14u32;
    if ($::runtime(byte_lookup(indices, 30)) != 217002961u32) return 15u32;
    if ($::runtime(byte_lookup(indices, 2)) != 11000187u32) return 16u32;
    if ($::runtime(byte_lookup(indices, -1)) != 0u32) return 17u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
