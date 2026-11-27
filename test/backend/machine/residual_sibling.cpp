// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>

#if TEST_MS_ABI
#define TEST_ABI __attribute__((ms_abi))
#else
#define TEST_ABI __attribute__((sysv_abi))
#endif

extern "C" TEST_ABI std::int64_t residual_sibling_entry(
    std::int64_t, std::int64_t, std::int64_t, std::int64_t,
    std::int64_t, std::int64_t, std::int64_t, std::int64_t);

int main() {
    constexpr auto expected = 37 + 2 * 17 + 3 * 23 + 5 * 13 + 7 * 31 +
                              11 * 19 + 13 * 11 + 17 * 29;
    return residual_sibling_entry(11, 13, 17, 19, 23, 29, 31, 37) != expected;
}
