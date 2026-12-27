// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdint>
#include <cstdio>

extern "C" void pair_results(uint64_t, uint64_t, uint32_t, uint64_t*);

extern "C" void division_results(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t*);

extern "C" void checked_memory_divide(const __int128*, const __int128*, __int128*);
extern "C" void checked_observed_divide(const __int128*, const __int128*, __int128*);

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
                std::array<uint64_t, 19> actual{};
                pair_results(low, high, count, actual.data());
                for (unsigned i = 0; i < expected.size(); ++i) {
                    if (actual[2*i] != uint64_t(expected[i]) || actual[2*i+1] != uint64_t(expected[i] >> 64)) {
                        std::fprintf(stderr, "operation %u count %u low %llx high %llx\n", i, count,
                                     static_cast<unsigned long long>(low), static_cast<unsigned long long>(high));
                        return 1;
                    }
                }
                if (actual[16] != uint32_t(int64_t(high) >> 19) ||
                    actual[17] != uint32_t(int64_t(high) >> 48) ||
                    actual[18] != uint8_t(low >> 8)) return 2;
            }
        }
    }
    const U top = U(1) << 127;
    const U word = U(1) << 64;
    const std::array<U, 12> values{0, 1, 3, word - 1, word, word + 1, top - 1,
        top, top + 1, ~U(0), U(0x123456789abcdef0) * word + 0xfedcba9876543210,
        U(0xfedcba9876543210) * word + 0x123456789abcdef0};
    for (const U n : values) {
        for (const U d : values) {
            if (!d || (n == top && d == ~U(0))) continue;
            const U quotient = U(__int128(n) / __int128(d));
            const U remainder = U(__int128(n) % __int128(d));
            for (const auto divide : {checked_memory_divide, checked_observed_divide}) {
                __int128 left = n, right = d;
                divide(&left, &right, &left);
                if (U(left) != quotient) return 4;
                left = n;
                divide(&left, &right, &right);
                if (U(right) != quotient) return 5;
            }
            const std::array<U, 9> expected{
                n / d, n % d, quotient, remainder, (n / d) * 31 + n % d, quotient * 31 + remainder,
                U(__int128(n) / 7), U(__int128(uint64_t(n)) % __int128(d)),
                uint64_t(n) / (uint64_t(d) | 1)};
            std::array<uint64_t, 18> actual{};
            division_results(uint64_t(n), uint64_t(n >> 64), uint64_t(d), uint64_t(d >> 64), actual.data());
            for (unsigned i = 0; i < expected.size(); ++i)
                if (actual[2*i] != uint64_t(expected[i]) || actual[2*i+1] != uint64_t(expected[i] >> 64))
                    return 3;
        }
    }
}
