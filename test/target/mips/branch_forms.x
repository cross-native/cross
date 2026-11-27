// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 path;

[[noinline]]
static u32 compare(in i32 x, in i32 y) {
    if (x == y) { path = 1u32; return 11u32; }
    if (x < -7i32) { path = 2u32; return 22u32; }
    if (x <= 0i32) { path = 3u32; return 33u32; }
    if ((u32)x > (u32)y) { path = 4u32; return 44u32; }
    if (x >= y) { path = 5u32; return 55u32; }
    if ((u32)x <= 127u32) { path = 6u32; return 66u32; }
    path = 7u32;
    return 77u32;
}

[[noinline]]
static u32 choose(in f32 x, in f32 y, in u32 left, in u32 right) {
    u32 lo = x < y ? left : right;
    u32 hi = x < y ? right : left;
    f32 chosen = x != y ? x : y;
    f32 other = left == right ? x : y;
    return (u32)(x != y) + lo * 3u32 + hi + (chosen == 2.0f32 ? 14u32 : 7u32) + (other == 2.0f32 ? 2u32 : 1u32);
}

struct packet { u8 bytes[13]; };
global volatile struct packet observed;

[[noinline]]
static void copy_packet(in struct packet* table, in u32 index, in struct packet* result) {
    observed = table[index];
    *result = observed;
}

[[noinline]]
static f64 widen(in u32 x) { return (f64)x; }
[[noinline]]
static f32 narrow(in u32 x) { return (f32)x; }

[[noinline]]
static f32 lesser(in f32 x, in f32 y) { return $::fmin(x, y); }
[[noinline]]
static f64 greater(in f64 x, in f64 y) { return $::fmax(x, y); }

#if $::has_feature($::feature::atomics)
global u32 [[atomic]] counter;

[[noinline]]
static u32 update(in u32 value) {
    $::atomic_store(&counter, value, $::memory::release);
    u32 old = $::atomic_fetch_add(&counter, 3u32, $::memory::acq_rel);
    u32 expected = value;
    if ($::atomic_compare_exchange(&counter, &expected, 0u32,
                                   $::memory::seq_cst, $::memory::acquire)) return 1u32;
    if (old != value || expected != value + 3u32) return 2u32;
    if (!$::atomic_compare_exchange(&counter, &expected, 11u32,
                                    $::memory::seq_cst, $::memory::acquire)) return 3u32;
    return $::atomic_load(&counter, $::memory::acquire) != 11u32;
}
#endif

[[noinline]]
static u32 boundary(in i32 x, in u32 u) {
    if (x < 1i32) {
        path = 8u32;
        if (x <= -1i32) return 1u32;
        return 2u32;
    }
    if (u < 1u32) { path = 9u32; return 3u32; }
    path = 10u32;
    return 4u32;
}

global u32 test_entry() {
    if (boundary((i32)0x80000000u32, 0u32) != 1u32 || path != 8u32) return 16u32;
    if (boundary(0i32, 1u32) != 2u32 || path != 8u32) return 17u32;
    if (boundary(1i32, 0u32) != 3u32 || path != 9u32) return 18u32;
    if (boundary(1i32, 0x80000000u32) != 4u32 || path != 10u32) return 19u32;
#if $::has_feature($::feature::atomics)
    if (update(0xfffffffeu32) != 0u32) return 21u32;
#endif
    struct packet table[2];
    struct packet result;
    for (u32 i = 0u32; i < 13u32; i = i + 1u32) {
        table[0u32].bytes[i] = (u8)i;
        table[1u32].bytes[i] = (u8)(31u32 - i);
    }
    copy_packet(&table[0u32], 1u32, &result);
    for (u32 i = 0u32; i < 13u32; i = i + 1u32) {
        if (result.bytes[i] != (u8)(31u32 - i)) return 11u32;
    }
    if (widen(0xffffffffu32) != 4294967295.0f64 || widen(7u32) != 7.0f64) return 12u32;
    if (narrow(0x80000081u32) != 2147483904.0f32 || narrow(7u32) != 7.0f32) return 13u32;
    union { u32 bits; f32 value; } nan;
    nan.bits = 0x7fc00000u32;
    if (lesser(nan.value, 3.0f32) != 3.0f32 || lesser(4.0f32, nan.value) != 4.0f32)
        return 14u32;
    if (greater(7.0f64, 8.0f64) != 8.0f64 || greater(8.0f64, 7.0f64) != 8.0f64)
        return 15u32;
    if (choose(1.0f32, 2.0f32, 8u32, 5u32) != 39u32) return 8u32;
    if (choose(2.0f32, 1.0f32, 3u32, 3u32) != 29u32) return 9u32;
    if (choose(2.0f32, 2.0f32, 4u32, 5u32) != 35u32) return 10u32;
    if (compare(2i32, 2i32) != 11u32 || path != 1u32) return 1u32;
    if (compare(-8i32, 0i32) != 22u32 || path != 2u32) return 2u32;
    if (compare(-7i32, 0i32) != 33u32 || path != 3u32) return 3u32;
    if (compare(1i32, 0i32) != 44u32 || path != 4u32) return 4u32;
    if (compare(1i32, -1i32) != 55u32 || path != 5u32) return 5u32;
    if (compare(127i32, 129i32) != 66u32 || path != 6u32) return 6u32;
    if (compare(128i32, 129i32) != 77u32 || path != 7u32) return 7u32;
    return 0u32;
}
