// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("aapcs64")]] global u32 c_atomics();
global u64 [[atomic]] shared;

[[noinline]] static u32 check8(in u8 seed) {
    volatile u8 [[atomic]] cell = seed;
    if ($::atomic_load(&cell, $::memory::relaxed) != seed) return 1u32;
    $::atomic_store(&cell, 5u8, $::memory::release);
    if ($::atomic_exchange(&cell, 7u8, $::memory::acq_rel) != 5u8) return 2u32;
    if ($::atomic_fetch_add(&cell, 2u8, $::memory::relaxed) != 7u8) return 3u32;
    if ($::atomic_fetch_sub(&cell, 3u8, $::memory::seq_cst) != 9u8) return 4u32;
    if ($::atomic_fetch_and(&cell, 3u8, $::memory::acquire) != 6u8) return 5u32;
    if ($::atomic_fetch_xor(&cell, 7u8, $::memory::release) != 2u8) return 6u32;
    if ($::atomic_fetch_or(&cell, 8u8, $::memory::acq_rel) != 5u8) return 7u32;
    u8 expected = 13u8;
    if (!$::atomic_compare_exchange(&cell, &expected, 21u8, $::memory::seq_cst, $::memory::acquire)) return 8u32;
    if (expected != 13u8) return 9u32;
    if ($::atomic_compare_exchange(&cell, &expected, 30u8, $::memory::acquire, $::memory::relaxed)) return 10u32;
    if (expected != 21u8 || cell != 21u8) return 11u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 5u8, $::memory::release, $::memory::relaxed)) return 18u32;
    if (expected != 21u8 || cell != 5u8) return 19u32;
    if ($::atomic_compare_exchange(&cell, &expected, 88u8, $::memory::relaxed, $::memory::relaxed)) return 20u32;
    if (expected != 5u8 || cell != 5u8) return 21u32;
    cell = 21u8;
    cell += 3u8;
    cell++;
    if ((cell *= 2u8) != 50u8) return 12u32;
    if ((cell /= 4u8) != 12u8) return 13u32;
    if ((cell %= 5u8) != 2u8) return 14u32;
    if ((cell <<= 2u8) != 8u8) return 15u32;
    if ((cell >>= 1u8) != 4u8) return 16u32;
    u8 sum = 0u8;
    for (u32 i = 0u32; i < 4u32; ++i) {
        sum += $::atomic_fetch_add(&cell, 1u8, $::memory::relaxed);
    }
    if (sum != 22u8) return 17u32;
    return 0u32;
}

[[noinline]] static u32 check16(in u16 seed) {
    volatile u16 [[atomic]] cell = seed;
    if ($::atomic_load(&cell, $::memory::relaxed) != seed) return 1u32;
    $::atomic_store(&cell, 5u16, $::memory::release);
    if ($::atomic_exchange(&cell, 7u16, $::memory::acq_rel) != 5u16) return 2u32;
    if ($::atomic_fetch_add(&cell, 2u16, $::memory::relaxed) != 7u16) return 3u32;
    if ($::atomic_fetch_sub(&cell, 3u16, $::memory::seq_cst) != 9u16) return 4u32;
    if ($::atomic_fetch_and(&cell, 3u16, $::memory::acquire) != 6u16) return 5u32;
    if ($::atomic_fetch_xor(&cell, 7u16, $::memory::release) != 2u16) return 6u32;
    if ($::atomic_fetch_or(&cell, 8u16, $::memory::acq_rel) != 5u16) return 7u32;
    u16 expected = 13u16;
    if (!$::atomic_compare_exchange(&cell, &expected, 21u16, $::memory::seq_cst, $::memory::acquire)) return 8u32;
    if (expected != 13u16) return 9u32;
    if ($::atomic_compare_exchange(&cell, &expected, 30u16, $::memory::acquire, $::memory::relaxed)) return 10u32;
    if (expected != 21u16 || cell != 21u16) return 11u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 5u16, $::memory::release, $::memory::relaxed)) return 18u32;
    if (expected != 21u16 || cell != 5u16) return 19u32;
    if ($::atomic_compare_exchange(&cell, &expected, 88u16, $::memory::relaxed, $::memory::relaxed)) return 20u32;
    if (expected != 5u16 || cell != 5u16) return 21u32;
    cell = 21u16;
    cell += 3u16;
    cell++;
    if ((cell *= 2u16) != 50u16) return 12u32;
    if ((cell /= 4u16) != 12u16) return 13u32;
    if ((cell %= 5u16) != 2u16) return 14u32;
    if ((cell <<= 2u16) != 8u16) return 15u32;
    if ((cell >>= 1u16) != 4u16) return 16u32;
    u16 sum = 0u16;
    for (u32 i = 0u32; i < 4u32; ++i) {
        sum += $::atomic_fetch_add(&cell, 1u16, $::memory::relaxed);
    }
    if (sum != 22u16) return 17u32;
    return 0u32;
}

[[noinline]] static u32 check32(in u32 seed) {
    volatile u32 [[atomic]] cell = seed;
    if ($::atomic_load(&cell, $::memory::relaxed) != seed) return 1u32;
    $::atomic_store(&cell, 5u32, $::memory::release);
    if ($::atomic_exchange(&cell, 7u32, $::memory::acq_rel) != 5u32) return 2u32;
    if ($::atomic_fetch_add(&cell, 2u32, $::memory::relaxed) != 7u32) return 3u32;
    if ($::atomic_fetch_sub(&cell, 3u32, $::memory::seq_cst) != 9u32) return 4u32;
    if ($::atomic_fetch_and(&cell, 3u32, $::memory::acquire) != 6u32) return 5u32;
    if ($::atomic_fetch_xor(&cell, 7u32, $::memory::release) != 2u32) return 6u32;
    if ($::atomic_fetch_or(&cell, 8u32, $::memory::acq_rel) != 5u32) return 7u32;
    u32 expected = 13u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 21u32, $::memory::seq_cst, $::memory::acquire)) return 8u32;
    if (expected != 13u32) return 9u32;
    if ($::atomic_compare_exchange(&cell, &expected, 30u32, $::memory::acquire, $::memory::relaxed)) return 10u32;
    if (expected != 21u32 || cell != 21u32) return 11u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 5u32, $::memory::release, $::memory::relaxed)) return 18u32;
    if (expected != 21u32 || cell != 5u32) return 19u32;
    if ($::atomic_compare_exchange(&cell, &expected, 88u32, $::memory::relaxed, $::memory::relaxed)) return 20u32;
    if (expected != 5u32 || cell != 5u32) return 21u32;
    cell = 21u32;
    cell += 3u32;
    cell++;
    if ((cell *= 2u32) != 50u32) return 12u32;
    if ((cell /= 4u32) != 12u32) return 13u32;
    if ((cell %= 5u32) != 2u32) return 14u32;
    if ((cell <<= 2u32) != 8u32) return 15u32;
    if ((cell >>= 1u32) != 4u32) return 16u32;
    u32 sum = 0u32;
    for (u32 i = 0u32; i < 4u32; ++i) {
        sum += $::atomic_fetch_add(&cell, 1u32, $::memory::relaxed);
    }
    if (sum != 22u32) return 17u32;
    return 0u32;
}

[[noinline]] static u32 check64(in u64 seed) {
    volatile u64 [[atomic]] cell = seed;
    if ($::atomic_load(&cell, $::memory::relaxed) != seed) return 1u32;
    $::atomic_store(&cell, 5u64, $::memory::release);
    if ($::atomic_exchange(&cell, 7u64, $::memory::acq_rel) != 5u64) return 2u32;
    if ($::atomic_fetch_add(&cell, 2u64, $::memory::relaxed) != 7u64) return 3u32;
    if ($::atomic_fetch_sub(&cell, 3u64, $::memory::seq_cst) != 9u64) return 4u32;
    if ($::atomic_fetch_and(&cell, 3u64, $::memory::acquire) != 6u64) return 5u32;
    if ($::atomic_fetch_xor(&cell, 7u64, $::memory::release) != 2u64) return 6u32;
    if ($::atomic_fetch_or(&cell, 8u64, $::memory::acq_rel) != 5u64) return 7u32;
    u64 expected = 13u64;
    if (!$::atomic_compare_exchange(&cell, &expected, 21u64, $::memory::seq_cst, $::memory::acquire)) return 8u32;
    if (expected != 13u64) return 9u32;
    if ($::atomic_compare_exchange(&cell, &expected, 30u64, $::memory::acquire, $::memory::relaxed)) return 10u32;
    if (expected != 21u64 || cell != 21u64) return 11u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 5u64, $::memory::release, $::memory::relaxed)) return 18u32;
    if (expected != 21u64 || cell != 5u64) return 19u32;
    if ($::atomic_compare_exchange(&cell, &expected, 88u64, $::memory::relaxed, $::memory::relaxed)) return 20u32;
    if (expected != 5u64 || cell != 5u64) return 21u32;
    cell = 21u64;
    cell += 3u64;
    cell++;
    if ((cell *= 2u64) != 50u64) return 12u32;
    if ((cell /= 4u64) != 12u64) return 13u32;
    if ((cell %= 5u64) != 2u64) return 14u32;
    if ((cell <<= 2u64) != 8u64) return 15u32;
    if ((cell >>= 1u64) != 4u64) return 16u32;
    u64 sum = 0u64;
    for (u32 i = 0u32; i < 4u32; ++i) {
        sum += $::atomic_fetch_add(&cell, 1u64, $::memory::relaxed);
    }
    if (sum != 22u64) return 17u32;
    return 0u32;
}

[[noinline]] static u32 signed_updates() {
    i64 [[atomic]] value = -65i64;
    if ((value /= 4i64) != -16i64) return 1u32;
    if ((value %= 5i64) != -1i64) return 2u32;
    if ((value >>= 3u32) != -1i64) return 3u32;
    value = -2i64;
    if ($::atomic_fetch_add(&value, 1i64, $::memory::acq_rel) != -2i64) return 4u32;
    return 0u32;
}

global u32 test_main() {
    if (check8(200u8) != 0u32) return 1u32;
    if (check16(50000u16) != 0u32) return 2u32;
    if (check32(0x80000000u32) != 0u32) return 3u32;
    if (check64(0xfedcba9876543210u64) != 0u32) return 4u32;
    if (signed_updates() != 0u32) return 5u32;
    shared = 19u64;
    if (c_atomics() != 0u32 || shared != 39u64) return 6u32;
    u32 values[2];
    u32 * [[atomic]] pointer = &values[0];
    if ($::atomic_exchange(&pointer, &values[1], $::memory::seq_cst) != &values[0]) return 7u32;
    if (pointer != &values[1]) return 8u32;
    $::atomic_signal_fence($::memory::seq_cst);
    $::atomic_thread_fence($::memory::relaxed);
    $::atomic_thread_fence($::memory::acquire);
    $::atomic_thread_fence($::memory::release);
    $::atomic_thread_fence($::memory::acq_rel);
    $::atomic_thread_fence($::memory::seq_cst);
    if (!$::atomic_is_lock_free(u8) || !$::atomic_is_lock_free(u16) ||
        !$::atomic_is_lock_free(u32) || !$::atomic_is_lock_free(u64) ||
        !$::atomic_is_lock_free(u128)) return 9u32;
    return 0u32;
}
