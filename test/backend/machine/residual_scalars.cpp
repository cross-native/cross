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
}
