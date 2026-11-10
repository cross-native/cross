// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that cross a call on a cold path, a call in a loop, and two calls
// on one path. test_entry returns zero when every result matches values
// computed independently; cold_call_saves.cmake checks which of them keep
// preserved registers.

global u32 refresh_calls = 0u32;
global u32 cache_tag = 0u32;
global u32 cache_value = 0u32;

// Another definition may replace a weak one, so calls of refresh change
// every register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 refresh(in u32 tag, in u32 seed) {
    refresh_calls += 1u32;
    return tag * 2654435761u32 + seed;
}

// The parameters cross one call, which only a cache miss runs.
[[noinline, runtime_only]]
global u32 cached(in u32 tag, in u32 seed, in u32 scale) {
    if (cache_tag != tag) {
        cache_value = refresh(tag, seed);
        cache_tag = tag;
    }
    return cache_value * scale + tag + seed;
}

// The same values cross a call in a loop, which may run more often than
// the function.
[[noinline, runtime_only]]
global u32 cached_loop(in u32 tag, in u32 seed, in u32 scale, in u32 count) {
    u32 total = 0u32;
    for (u32 k = 0u32; k < count; ++k) {
        if (cache_tag != tag + k) {
            cache_value = refresh(tag + k, seed);
            cache_tag = tag + k;
        }
        total += cache_value * scale + seed;
    }
    return total;
}

// The parameters cross two calls on one path.
[[noinline, runtime_only]]
global u32 cached_twice(in u32 tag, in u32 seed, in u32 scale) {
    if (cache_tag != tag) {
        cache_value = refresh(tag, seed) ^ refresh(seed, tag);
        cache_tag = tag;
    }
    return cache_value * scale + tag + seed;
}

global i32 test_entry() {
    if (cached(5u32, 7u32, 3u32) != 0x45402180u32) return 1;
    if (cached(5u32, 9u32, 4u32) != 0x5c5581feu32 || refresh_calls != 1u32) return 2;
    if (cached_loop(10u32, 3u32, 5u32, 4u32) != 0x25d7554eu32 || refresh_calls != 5u32) return 3;
    if (cached_twice(40u32, 6u32, 7u32) != 0x6156f54eu32) return 4;
    if (cached_twice(40u32, 6u32, 9u32) != 0x7d26a90eu32 || refresh_calls != 7u32) return 5;
    return 0;
}
