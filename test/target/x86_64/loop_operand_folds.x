// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 forward(in const u32 *a, in u32 seed) {
    for (u32 k = 0u32; k < 32u32; ++k)
        seed = (seed * 5u32) ^ a[k];
    return seed;
}

// The first visit wraps. Both reads lie in the supplied array.
[[noinline]] global u32 wrapping(in const u32 *a, in u32 seed) {
    u32 k = 0xfffffffeu32;
    do {
        seed = seed * 5u32 + a[k + 2u32];
        k += 2u32;
    } while (k != 2u32);
    return seed;
}

[[noinline]] global u32 step(in u32 x) { return (x ^ 319u32) * 11u32; }

[[noinline]] global u32 guarded(in bool enabled, in u32 x) {
    if (enabled) x = step(x);
    return x;
}

[[noinline]] global u32 masked(in u32 key, in u32 n) {
    u32 sum = key;
    for (u32 i = 0u32; i < n; ++i) {
        if ((key & 32u32) != 0u32) sum = step(sum);
        sum ^= key + i;
    }
    return sum;
}

[[noinline]] static u64 mix_pair(in u64 a, in u64 b) {
    return (a + b) ^ (a >> 11);
}

[[noinline]] static u64 mix_twice(in u64 a, in u64 b) {
    const u64 first = mix_pair(a, b);
    return mix_pair(first * 5u64, b + 7u64);
}

[[noinline]] global u64 repeat_pairs(in u64 seed, in uptr passes) {
    for (uptr i = 0; i < passes; ++i) seed = mix_twice(seed, i);
    return seed;
}

[[noinline]] global void update_rows(in i32 *a, in i32 *b, in i32 *c, in i32 *d, in uptr n) {
    for (uptr i = 0; i < n; ++i) {
        const uptr k = i & 31;
        i32 x = b[k] - 17;
        i32 y = a[k] + x;
        if (y < 0) {
            y = -y;
            x = (i32)(((i64)(-x) * 19) >> 4);
        }
        const i32 t = d[k] + 3;
        c[k] += t;
        d[k] = t;
        a[k] = y;
        b[k] = x;
    }
}

global u32 test_entry() {
    u32 data[32];
    for (u32 i = 0u32; i < 32u32; ++i) data[i] = step(i);
    for (u32 seed = 0u32; seed < 70u32; ++seed) {
        u32 want = seed;
        for (u32 j = 0u32; j < 32u32; ++j)
            want = (want * 5u32) ^ data[j];
        if (forward(data, seed) != want) return 1u32;
        if (wrapping(data, seed) != (seed * 5u32 + data[0]) * 5u32 + data[2]) return 2u32;
        if (guarded((bool)0u8, seed) != seed || guarded((bool)1u8, seed) != step(seed)) return 3u32;
        for (u32 n = 0u32; n < 5u32; ++n) {
            u32 acc = seed;
            for (u32 j = 0u32; j < n; ++j) {
                acc = ((seed / 32u32) & 1u32) != 0u32 ? step(acc) : acc;
                acc ^= seed + j;
            }
            if (masked(seed, n) != acc) return 4u32;
        }
    }
    i32 a[2] = {12, -20};
    i32 b[2] = {19, 1};
    i32 c[2] = {3, 4};
    i32 d[2] = {5, 6};
    update_rows(a, b, c, d, 2);
    if (a[0] != 14 || a[1] != 36 || b[0] != 2 || b[1] != 19 ||
        c[0] != 11 || c[1] != 13 || d[0] != 8 || d[1] != 9) return 6u32;
    u64 state = 950189370231u64;
    for (uptr n = 0; n < 13; ++n) {
        if (repeat_pairs(950189370231u64, n) != state) return 5u32;
        const u64 scaled = ((state + n) ^ (state >> 11)) * 5u64;
        state = (scaled + n + 7u64) ^ (scaled >> 11);
    }
    return 0u32;
}
