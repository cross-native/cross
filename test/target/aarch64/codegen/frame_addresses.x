// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global u32 advance(in u32 n) {
    return n + 1u32;
}

[[noinline, runtime_only]] global u32 update(in u32 *p, in u32 amount) {
    *p += amount;
    return *p;
}

// Loop-invariant addresses read only by the second call.
[[noinline, runtime_only]] global u32 accumulate(in u32 n) {
    if (!n) return 71u32;
    u32 a = 0u32;
    u32 b = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 amount = advance(i);
        if (i & 1u32) update(&a, amount);
        else update(&b, amount);
    }
    return 3u32 * a + b;
}

[[noinline, runtime_only]] global u32 remember(in u32 **slot, in u32 *p) {
    *slot = p;
    return *p;
}

[[noinline, runtime_only]] global u32 choose(in u32 n) {
    u32 left = 13u32;
    u32 right = 17u32;
    u32 *p = &left;
    for (u32 i = 0u32; i < n; ++i) {
        u32 *saved;
        u32 before = remember(&saved, p);
        u32 after = update(p, advance(i));
        if (saved != p || *saved != after || after != before + i + 1u32)
            return 0u32;
        if (i & 1u32) p = &left;
        else p = &right;
    }
    return *p + left + right;
}

[[noinline, runtime_only]] global u32 dynamic(in u32 n) {
    u32 sum = 7u32;
    uptr start = $::stack_address();
    for (u32 i = 0u32; i < 3u32; ++i) {
        stack volatile u32 data[n + i];
        data[n - 1u32] = advance(i);
        update(&sum, data[n - 1u32]);
        if (data[n - 1u32] != i + 1u32) return 0u32;
    }
    if (start != $::stack_address()) return 0u32;
    return sum;
}

[[noinline, runtime_only]] global u32 distant(in u32 n) {
    stack u32 first[2049];
    stack u32 second[2050];
    first[0] = 5u32;
    second[0] = 9u32;
    for (u32 i = 0u32; i < n; ++i) {
        update(first, advance(i));
        update(second, i);
    }
    return first[0] * 3u32 + second[0];
}

// Two uses of one address. With no preserved colors available the
// allocator must provide both reads even when optimizing for size.
[[noinline, runtime_only]] global u32 twice(in u32 n) {
    u32 value = 2u32;
    for (u32 i = 0u32; i < n; ++i) {
        update(&value, advance(i));
        update(&value, advance(n));
    }
    return value;
}

[[noinline, runtime_only]] global u32 cold(in u32 run) {
    if (!run) return 5u32;
    u32 value = 8u32;
    for (u32 i = 0u32; i < 4u32; ++i) update(&value, advance(i));
    return value;
}

// Both the entry and the loop need the same four-instruction multiplier.
[[noinline, runtime_only]] global u64 mix_calls(in u32 count, in u64 hash) {
    hash *= 0x5cb8765412349abdu64;
    for (u32 i = 0u32; i < count; ++i) {
        if (i == 17u32) hash ^= (u64)advance(i);
        hash = (hash + advance(i)) * 0x5cb8765412349abdu64;
    }
    return hash;
}

global u32 test_main() {
    if (accumulate(0u32) != 71u32 || accumulate(10u32) != 115u32) return 1u32;
    if (choose(4u32) != 57u32 || choose(5u32) != 68u32) return 2u32;
    if (dynamic(1131u32) != 13u32) return 3u32;
    if (distant(4u32) != 60u32) return 4u32;
    if (cold(0u32) != 5u32 || cold(1u32) != 18u32) return 5u32;
    if (twice(3u32) != 20u32) return 6u32;
    if (mix_calls(0u32, 7u64) != 0x890b3c4c7f703b2bu64 ||
        mix_calls(23u32, 7u64) != 0xc7b6be3e2ba06f8du64) return 7u32;
    return 0u32;
}
