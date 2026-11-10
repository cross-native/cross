// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// What inlining adds to its caller and to the group. A helper that a loop
// calls is inlined into a small caller but stays a call in a caller already
// larger than -finline-large-function, also when the loop comes from a
// function that the caller must inline. A helper called outside loops is
// inlined when inlining it at all of its calls adds little to the group,
// counting off its body, and stays a call when many functions call it.
// test_entry returns zero when every result matches its [[noinline]] twin.

global u32 budget_words[16];

// About thirty instructions.
static u32 churn(in u32 value, in u32 salt) {
    u32 x = value ^ (salt << 5u32);
    x += x >> 3u32;
    x ^= salt + 11u32;
    x += x << 4u32;
    x ^= x >> 7u32;
    x -= value;
    x ^= x << 9u32;
    x += salt >> 2u32;
    x ^= x >> 13u32;
    x += x << 3u32;
    x ^= value >> 1u32;
    x += x >> 6u32;
    x ^= salt;
    x += x << 2u32;
    return x ^ (x >> 15u32);
}

[[noinline]] static u32 churn_call(in u32 value, in u32 salt) {
    return churn(value, salt);
}

// Callers must inline this loop of calls.
[[always_inline]] static u32 rounds(in u32 seed, in u32 count) {
    u32 total = seed;
    for (u32 index = 0u32; index < count; index += 1u32) total = churn(total, index);
    return total;
}

global u32 small_loop(in u32 seed, in u32 count) {
    u32 total = seed;
    for (u32 index = 0u32; index < count; index += 1u32) total = churn(total, index);
    return total;
}

global u32 small_rounds(in u32 seed, in u32 count) {
    return rounds(seed, count);
}

#define STEP(i) budget_words[(i) & 15u32] = (budget_words[((i) + 3u32) & 15u32] << 3u32) + (seed ^ (i));
#define STEP4(i) STEP(i) STEP((i) + 1) STEP((i) + 2) STEP((i) + 3)
#define STEP16(i) STEP4(i) STEP4((i) + 4) STEP4((i) + 8) STEP4((i) + 12)
#define STEP64(i) STEP16(i) STEP16((i) + 16) STEP16((i) + 32) STEP16((i) + 48)
#define STEP512(i) STEP64(i) STEP64((i) + 64) STEP64((i) + 128) STEP64((i) + 192) \
    STEP64((i) + 256) STEP64((i) + 320) STEP64((i) + 384) STEP64((i) + 448)

// Several thousand instructions before the loop.
global u32 large_loop(in u32 seed, in u32 count) {
    STEP512(0u32)
    u32 total = seed ^ budget_words[seed & 15u32];
    for (u32 index = 0u32; index < count; index += 1u32) total = churn(total, index);
    return total;
}

global u32 large_rounds(in u32 seed, in u32 count) {
    STEP512(1u32)
    return rounds(seed ^ budget_words[seed & 15u32], count);
}

// Inlined at two calls, it adds less than its own body.
static u32 blend(in u32 a, in u32 b) {
    u32 x = a ^ (b << 3u32);
    x += x >> 5u32;
    x ^= b + 7u32;
    x += x << 2u32;
    x ^= x >> 11u32;
    x -= a;
    x ^= x << 6u32;
    x += b >> 1u32;
    return x ^ (x >> 9u32);
}

// The same body, at three calls.
static u32 blend3(in u32 a, in u32 b) {
    u32 x = a ^ (b << 3u32);
    x += x >> 5u32;
    x ^= b + 7u32;
    x += x << 2u32;
    x ^= x >> 11u32;
    x -= a;
    x ^= x << 6u32;
    x += b >> 1u32;
    return x ^ (x >> 9u32);
}

[[noinline]] static u32 blend_call(in u32 a, in u32 b) {
    u32 x = a ^ (b << 3u32);
    x += x >> 5u32;
    x ^= b + 7u32;
    x += x << 2u32;
    x ^= x >> 11u32;
    x -= a;
    x ^= x << 6u32;
    x += b >> 1u32;
    return x ^ (x >> 9u32);
}

// A small helper that six functions call.
static u32 nudge(in u32 a, in u32 b) {
    u32 x = a + (b << 2u32);
    x ^= x >> 3u32;
    x += x << 5u32;
    x ^= b >> 1u32;
    return x + b;
}

[[noinline]] static u32 nudge_call(in u32 a, in u32 b) {
    u32 x = a + (b << 2u32);
    x ^= x >> 3u32;
    x += x << 5u32;
    x ^= b >> 1u32;
    return x + b;
}

global u32 pair_one(in u32 a, in u32 b) { return blend(a, b) ^ blend3(b, a) ^ nudge(a, a ^ b); }
global u32 pair_two(in u32 a, in u32 b) { return blend(b, a) + blend3(a, b) + nudge(b, a + b); }
global u32 pair_three(in u32 a, in u32 b) { return blend3(a ^ b, b) - nudge(a, b); }
global u32 nudge_four(in u32 a, in u32 b) { return nudge(a ^ b, b); }
global u32 nudge_five(in u32 a, in u32 b) { return nudge(a, b - a); }
global u32 nudge_six(in u32 a, in u32 b) { return nudge(b, a); }

[[noinline]] static u32 large_reference(in u32 seed, in u32 count) {
    STEP512(0u32)
    u32 total = seed ^ budget_words[seed & 15u32];
    for (u32 index = 0u32; index < count; index += 1u32) total = churn_call(total, index);
    return total;
}

[[noinline]] static u32 rounds_reference(in u32 seed, in u32 count) {
    STEP512(1u32)
    u32 total = seed ^ budget_words[seed & 15u32];
    for (u32 index = 0u32; index < count; index += 1u32) total = churn_call(total, index);
    return total;
}

[[noinline]] static void clear_words() {
    for (u32 index = 0u32; index < 16u32; index += 1u32) budget_words[index] = index * 3u32;
}

global u32 test_entry() {
    const u32 seed = $::runtime(1234u32);
    const u32 count = $::runtime(7u32);
    u32 expected = seed;
    for (u32 index = 0u32; index < count; index += 1u32) expected = churn_call(expected, index);
    if (expected != 2668727196u32) return 11u32;
    if (small_loop(seed, count) != expected) return 1u32;
    if (small_rounds(seed, count) != expected) return 2u32;
    clear_words();
    const u32 large = large_loop(seed, count);
    clear_words();
    if (large != large_reference(seed, count) || large != 3235692705u32) return 3u32;
    clear_words();
    const u32 grown = large_rounds(seed, count);
    clear_words();
    if (grown != rounds_reference(seed, count) || grown != 3235692705u32) return 4u32;
    const u32 a = $::runtime(77u32);
    const u32 b = $::runtime(5u32);
    if (pair_one(a, b) != (blend_call(a, b) ^ blend_call(b, a) ^ nudge_call(a, a ^ b))) return 5u32;
    if (pair_two(a, b) != blend_call(b, a) + blend_call(a, b) + nudge_call(b, a + b)) return 6u32;
    if (pair_three(a, b) != blend_call(a ^ b, b) - nudge_call(a, b)) return 7u32;
    if (nudge_four(a, b) != nudge_call(a ^ b, b)) return 8u32;
    if (nudge_five(a, b) != nudge_call(a, b - a)) return 9u32;
    if (nudge_six(a, b) != nudge_call(b, a)) return 10u32;
    if (pair_one(a, b) != 247412u32 || pair_two(a, b) != 269825u32 ||
        pair_three(a, b) != 27397u32 || nudge_four(a, b) != 2874u32 ||
        nudge_five(a, b) != 2684347852u32 || nudge_six(a, b) != 9541u32) return 12u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
