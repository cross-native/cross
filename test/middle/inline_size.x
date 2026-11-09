// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Helpers whose inlining the size estimate decides, each beside a
// [[noinline]] twin that computes the same result through a call: field
// arithmetic through pointers, a mode that constant arguments select,
// `out` and `inout` parameters, locals whose address a helper receives, a
// local record, and direct and mutual recursion. test_entry returns zero
// when every inlined result matches its twin and the expected constants.

struct inline_vec { f32 x; f32 y; f32 z; };
struct inline_span { u32 low; u32 high; };

global struct inline_vec inline_points[8];
global u32 inline_words[8];

// Three loads, adds, and stores: no larger than its call at -O2.
static void vec_add(struct inline_vec *sum, const struct inline_vec *a,
                    const struct inline_vec *b) {
    sum->x = a->x + b->x;
    sum->y = a->y + b->y;
    sum->z = a->z + b->z;
}

[[noinline]] static void vec_add_call(struct inline_vec *sum, const struct inline_vec *a,
                                      const struct inline_vec *b) {
    sum->x = a->x + b->x;
    sum->y = a->y + b->y;
    sum->z = a->z + b->z;
}

// A mode selects one of two arms; a constant mode leaves one arm.
static u32 shaped(in u32 value, in u32 mode) {
    if (mode == 0u32) return (value << 3u32) - value;
    u32 mixed = value ^ (value >> 7u32);
    mixed = mixed * 2654435761u32;
    mixed ^= mixed >> 13u32;
    mixed += mode * 40503u32;
    return mixed ^ (mixed >> 9u32);
}

[[noinline]] static u32 shaped_call(in u32 value, in u32 mode) {
    if (mode == 0u32) return (value << 3u32) - value;
    u32 mixed = value ^ (value >> 7u32);
    mixed = mixed * 2654435761u32;
    mixed ^= mixed >> 13u32;
    mixed += mode * 40503u32;
    return mixed ^ (mixed >> 9u32);
}

// Small and large helpers with output parameters.
static void halves(in u32 value, out u32 high, out u32 low) {
    high = value >> 16u32;
    low = value & 0xffffu32;
}

static u32 digest(in u32 value, out u32 parity, inout u32 total) {
    u32 bits = value;
    u32 count = 0u32;
    while (bits != 0u32) {
        bits &= bits - 1u32;
        count += 1u32;
    }
    parity = count & 1u32;
    total += count * 3u32 + (value % 7u32);
    if (value > 1000u32) total ^= value >> 3u32;
    return count;
}

[[noinline]] static u32 digest_call(in u32 value, out u32 parity, inout u32 total) {
    u32 bits = value;
    u32 count = 0u32;
    while (bits != 0u32) {
        bits &= bits - 1u32;
        count += 1u32;
    }
    parity = count & 1u32;
    total += count * 3u32 + (value % 7u32);
    if (value > 1000u32) total ^= value >> 3u32;
    return count;
}

// Writes through a pointer to a local of its caller.
static void accumulate(u32 *cell, in u32 amount) {
    *cell = *cell * 3u32 + amount;
}

// A local record that a helper fills and one whose address escapes.
static void fill_span(struct inline_span *span, in u32 seed) {
    span->low = seed * 5u32;
    span->high = seed + 9u32;
}

[[noinline]] static u32 read_span(const struct inline_span *span) {
    return span->low ^ span->high;
}

// Direct and mutual recursion stay calls of the recursive function.
static u32 tri(in u32 n) {
    if (n == 0u32) return 0u32;
    return n + tri(n - 1u32);
}

static u32 odd_steps(in u32 n);

static u32 even_steps(in u32 n) {
    if (n == 0u32) return 1u32;
    return odd_steps(n - 1u32);
}

static u32 odd_steps(in u32 n) {
    if (n == 0u32) return 0u32;
    return even_steps(n - 1u32);
}

global u32 vectors_outside(in u32 index) {
    struct inline_vec sum;
    vec_add(&sum, &inline_points[index & 7u32], &inline_points[(index + 1u32) & 7u32]);
    struct inline_vec check;
    vec_add_call(&check, &inline_points[index & 7u32], &inline_points[(index + 1u32) & 7u32]);
    if (sum.x != check.x || sum.y != check.y || sum.z != check.z) return 1u32;
    vec_add(&inline_points[0], &inline_points[0], &sum);
    return sum.x == 12.0f32 ? 0u32 : 2u32;
}

global u32 vectors_loop(in u32 count) {
    struct inline_vec total = {0.0f32, 0.0f32, 0.0f32};
    for (u32 index = 0u32; index < count; index += 1u32)
        vec_add(&total, &total, &inline_points[index & 7u32]);
    return (u32)(total.x + total.y * 2.0f32 + total.z * 4.0f32);
}

global u32 modes(in u32 value, in u32 mode) {
    const u32 fixed = shaped(value, 0u32) + shaped(value, 3u32);
    if (fixed != shaped_call(value, 0u32) + shaped_call(value, 3u32)) return 0xffffffffu32;
    return fixed ^ shaped(value, mode) ^ (shaped(value, mode + 1u32) << 1u32);
}

global u32 outputs(in u32 value) {
    u32 high;
    u32 low;
    halves(value, high, low);
    u32 parity;
    u32 total = high;
    u32 count = digest(value, parity, total);
    u32 parity_twin;
    u32 total_twin = high;
    if (count != digest_call(value, parity_twin, total_twin) ||
        parity != parity_twin || total != total_twin) return 0xffffffffu32;
    const u32 more = digest(value ^ 0x5a5a5a5au32, parity, total);
    if (more != digest_call(value ^ 0x5a5a5a5au32, parity_twin, total_twin) ||
        parity != parity_twin || total != total_twin) return 0xfffffffeu32;
    count += more;
    return (low + total * 7u32) ^ (count << 24u32) ^ (parity << 31u32);
}

global u32 outputs_loop(in u32 count) {
    u32 total = 0u32;
    u32 twin = 0u32;
    for (u32 index = 0u32; index < count; index += 1u32) {
        u32 parity;
        const u32 count = digest(index * 2654435761u32, parity, total);
        total += count + parity;
        u32 twin_parity;
        const u32 twin_count = digest_call(index * 2654435761u32, twin_parity, twin);
        twin += twin_count + twin_parity;
    }
    return total == twin ? total : 0u32;
}

global u32 locals(in u32 seed) {
    u32 cell = seed;
    accumulate(&cell, 4u32);
    accumulate(&cell, seed);
    struct inline_span kept;
    fill_span(&kept, seed);
    struct inline_span shared;
    fill_span(&shared, cell);
    return cell + kept.low + kept.high + read_span(&shared);
}

global u32 recursion(in u32 n) {
    return tri(n) * 2u32 + even_steps(n) + odd_steps(n + 1u32) * 4u32;
}

global u32 test_entry() {
    for (u32 index = 0u32; index < 8u32; index += 1u32) {
        inline_points[index].x = (f32)index + 0.5f32;
        inline_points[index].y = (f32)(index * 2u32);
        inline_points[index].z = 1.0f32 - (f32)index;
        inline_words[index] = index * 7u32;
    }
    if (vectors_outside($::runtime(5u32)) != 0u32) return 1u32;
    if (vectors_loop($::runtime(10u32)) != 114u32) return 2u32;
    if (modes($::runtime(1234u32), $::runtime(0u32)) != 1506200679u32) return 3u32;
    if (modes($::runtime(99u32), $::runtime(7u32)) != 1591030868u32) return 4u32;
    if (outputs($::runtime(0x12345678u32)) != 3608135641u32) return 5u32;
    if (outputs($::runtime(77u32)) != 1527713969u32) return 6u32;
    if (locals($::runtime(6u32)) != 430u32) return 7u32;
    if (recursion($::runtime(9u32)) != 90u32) return 8u32;
    if (recursion($::runtime(12u32)) != 161u32) return 9u32;
    if (outputs_loop($::runtime(6u32)) != 48688710u32) return 10u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
