// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdint>
#include <cstdio>

extern "C" void pair_results(uint64_t, uint64_t, uint32_t, uint64_t*);

int main() {
    using U = unsigned __int128;
    for (auto low : {UINT64_MAX, UINT64_C(0), UINT64_C(0x7123456789abcdef)}) {
        for (auto high : {UINT64_C(1), UINT64_C(0xfedcba9876543210)}) {
            const U x = (U(high) << 64) | low;
            const U y = (U(low) << 64) | high;
            for (uint32_t count : {0U, 1U, 31U, 63U, 64U, 65U, 96U, 127U, 128U, 193U}) {
                const unsigned k = count & 127U;
                const std::array<U, 8> expected{x << k, x >> k, U(__int128(x) >> k), x + y, x - y,
                    x * y, U(__int128(int64_t(low)) * int64_t(high)), U(low) * high};
                std::array<uint64_t, 18> actual{};
                pair_results(low, high, count, actual.data());
                for (unsigned i = 0; i < expected.size(); ++i) {
                    if (actual[2*i] != uint64_t(expected[i]) || actual[2*i+1] != uint64_t(expected[i] >> 64)) {
                        std::fprintf(stderr, "operation %u count %u low %llx high %llx\n", i, count,
                                     static_cast<unsigned long long>(low), static_cast<unsigned long long>(high));
                        return 1;
                    }
                }
                if (actual[16] != uint32_t(int64_t(high) >> 19) ||
                    actual[17] != uint32_t(int64_t(high) >> 48)) return 2;
            }
        }
    }
}
