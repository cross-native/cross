// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <bit>
#include <cstdint>
#include <limits>

#if TEST_MS_ABI
#define TEST_ABI __attribute__((ms_abi))
#else
#define TEST_ABI __attribute__((sysv_abi))
#endif

extern "C" {
TEST_ABI int atomic_entry();
TEST_ABI int int128_float_entry();
TEST_ABI float residual_uw_to_float(std::uint64_t);
TEST_ABI double residual_uw_to_double(std::uint64_t);
TEST_ABI std::uint64_t residual_float_to_uw(float);
TEST_ABI std::uint64_t residual_double_to_uw(double);
TEST_ABI double residual_minimum(double, double);
TEST_ABI float residual_maximum(float, float);
TEST_ABI std::int64_t residual_signed_widen(std::int8_t);
TEST_ABI std::uint64_t residual_unsigned_widen(std::uint32_t, std::uint32_t);
TEST_ABI bool residual_same(double, double);
TEST_ABI bool residual_ordered(double, double);
TEST_ABI double residual_select(double, double, double, double);
TEST_ABI double residual_float_math(float, float, const float*);
TEST_ABI std::int32_t residual_round_trip(std::int32_t);
TEST_ABI double residual_phi(bool, bool);
TEST_ABI void residual_wide_copy(unsigned __int128*, const unsigned __int128*, std::int8_t);
TEST_ABI std::uint32_t residual_dispatch(std::uint8_t, std::uint32_t);
TEST_ABI std::uint32_t residual_exhaustive_dispatch(std::uint32_t, std::uint32_t);
}

int main() {
    if (atomic_entry() != 35 || int128_float_entry() != 180) return 1;

    constexpr std::uint64_t high = std::uint64_t{1} << 63;
    if (residual_uw_to_float(31) != 31.0f ||
        residual_uw_to_float(high + (std::uint64_t{1} << 40)) != 0x1.000002p63f ||
        residual_uw_to_double(high + 2048) != 0x1.0000000000001p63) return 2;
    if (residual_float_to_uw(31.75f) != 31 ||
        residual_float_to_uw(0x1.000002p63f) != high + (std::uint64_t{1} << 40) ||
        residual_double_to_uw(0x1.0000000000001p63) != high + 2048) return 3;

    const auto double_nan = std::numeric_limits<double>::quiet_NaN();
    const auto float_nan = std::numeric_limits<float>::quiet_NaN();
    if (residual_minimum(3.0, -1.0) != -1.0 ||
        residual_minimum(double_nan, 3.0) != 3.0 ||
        std::bit_cast<std::uint64_t>(residual_minimum(-0.0, 0.0)) != high ||
        residual_maximum(1.0f, float_nan) != 1.0f ||
        residual_maximum(-1.0f, 3.0f) != 3.0f) return 4;
    if (residual_signed_widen(-113) != -113 ||
        residual_unsigned_widen(0xffffffffU, 4) != 3) return 5;
    if (!residual_same(-0.0, 0.0) || residual_same(double_nan, double_nan) ||
        residual_ordered(double_nan, 0.0) || !residual_ordered(-1.0, 0.0) ||
        residual_select(1, 2, 3.25, -0.0) != 3.25 ||
        std::bit_cast<std::uint64_t>(residual_select(double_nan, 2, 3.25, -0.0)) != high) return 6;
    const float factor = 2.0f;
    if (residual_float_math(6.0f, 2.0f, &factor) != -8.5 ||
        residual_round_trip(-15) != -7 ||
        residual_phi(true, false) != 0.0 || residual_phi(true, true) != -2.5 ||
        residual_phi(false, true) != 3.75) return 7;
    const unsigned __int128 input = (static_cast<unsigned __int128>(high) << 64) + 3;
    unsigned __int128 output = 0;
    residual_wide_copy(&output, &input, -4);
    if (output != input - 4) return 8;

    constexpr std::uint32_t value = 79;
    const std::uint32_t expected[] = {
        value + 11, value * 5, value ^ 21, value - 17, value >> 2,
        value | 128, value / 3, value & 31, ~value, value * 7, value ^ 75, value + 23,
    };
    for (unsigned key = 0; key < 256; ++key) {
        if (residual_dispatch(static_cast<std::uint8_t>(key), value) !=
                (key < 12 ? expected[key] : 101)) return 9;
        if (residual_exhaustive_dispatch(key | 0xf0000000U, value) != expected[key & 7])
            return 10;
    }
}
