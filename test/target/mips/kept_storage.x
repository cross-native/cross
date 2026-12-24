// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Functions of an ABI whose calls keep HI, LO and the FPRs. Their products,
// divisions and calls of functions that change these leave no trace.
global volatile u32 seed;
global volatile f32 numbers[24];

[[noinline, abi("x32")]] static u32 ordinary(in u32 x) {
    f32 sum = 0.0f32;
    for (i32 i = 0; i < 24; i++) sum = sum * 3.0f32 + numbers[i];
    if (sum == 1.0f32) return 0;
    return x * 40503u32 + x / (seed + 7u32);
}

typedef [[abi("x32")]] u32 Change(in u32 x);
static Change *volatile change = ordinary;

[[noinline, abi("quiet")]] static u32 product(in u32 x) { return x * 40503u32; }

static u32 calls;
[[noinline, abi("quiet")]] static u32 sometimes(in u32 x) {
    if (x & 1u32) change(x);
    calls++;
    return x;
}

[[noinline, abi("quiet")]] static u32 always(in u32 x) { return change(x + 1u32); }

[[noinline, abi("quiet")]] static u32 repeated(in u32 x, in u32 n) {
    u32 sum = 1;
    for (u32 i = 1; i <= n; i++) sum = sum * x + x / i;
    return sum;
}

[[noinline, abi("quiet")]] static u32 stated(in u32 x) {
    u32 high, low;
    $::_mthi(x);
    $::_mtlo(x + 1u32);
    const u32 changed = x * 5u32 * seed;
    $::_mfhi(high);
    $::_mflo(low);
    return high * 3u32 + low + changed;
}

[[noinline, abi("quiet")]] static u32 observed(in u32 x) {
    u32 high;
    const u32 changed = x * seed;
    $::_mfhi(high);
    return high + changed;
}

[[noinline]] static void set() {
    $::_mthi(0x12345678u32);
    $::_mtlo(0x5abcdef0u32);
}

[[noinline]] static u32 changed_since() {
    u32 high, low;
    $::_mfhi(high);
    $::_mflo(low);
    return high ^ 0x12345678u32 | low ^ 0x5abcdef0u32;
}

static u32 failures;

#define CHECK(call, expected) { \
    const f32 a = numbers[0], b = numbers[1], c = numbers[2], d = numbers[3]; \
    set(); \
    const u32 result = call; \
    failures <<= 1; \
    if (changed_since() != 0u32 || result != (expected)) failures |= 1u32; \
    failures <<= 1; \
    if (a + b * c - d != 3.0f32) failures |= 1u32; \
}

[[noinline]] static void check(in u32 three) {
    CHECK(product(three), 121509u32)
    CHECK(sometimes(three - 1u32), 2u32)
    CHECK(sometimes(three), 3u32)
    CHECK(always(three), 162012u32)
    CHECK(repeated(three, 4u32), 174u32)
    CHECK(stated(three), 58u32)
    CHECK(observed(three), 0x12345681u32)
}

global u32 test_entry() {
    seed = 3;
    for (i32 i = 0; i < 24; i++) numbers[i] = (f32)(i + 1);
    check(seed);
    return failures;
}
