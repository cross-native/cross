// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdint>
#include <cstring>

using u64 = std::uint64_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;

#if TEST_MS_ABI
#define ABI [[gnu::ms_abi]]
#else
#define ABI [[gnu::sysv_abi]]
#endif
extern "C" ABI u64 operand_pressure(u64, u64, u8*, const u8*, std::size_t);

static u64 reference(u64 seed, u64 rounds, u8* output, const u8* input,
                     std::size_t count) {
    u64 a = seed, b = seed ^ 0x85ebca77, c = seed + 3, d = seed + 5;
    u64 e = seed * 11, f = seed * 17, g = seed ^ 0xc2b2ae3d, h = seed * 19;
    u64 i = seed + 7, j = seed + 13, k = seed * 23, l = seed + 29;
    for (u64 n = 0; n != rounds; ++n) {
        const u64 divisor = (d & 1023) + 1;
        const u64 quotient = a / divisor, remainder = a % divisor;
        const i64 negative = -static_cast<i64>(b >> 1);
        const i64 signed_divisor = static_cast<i64>((c & 255) + 1);
        const i64 signed_quotient = negative / signed_divisor;
        const i64 signed_remainder = negative % signed_divisor;
        const auto product = static_cast<unsigned __int128>(e) * f;
        const auto signed_product = static_cast<__int128>(negative) * signed_quotient;
        const u64 shifted = (g << (h & 63)) ^ (i >> (j & 63));
        const auto byte = static_cast<u8>(quotient ^ remainder ^ l);
        std::memset(output, byte, count + 8);
        std::memcpy(output + 3, input + 1, count);
        a = quotient + e + static_cast<u64>(product);
        b = remainder + shifted + k;
        c ^= static_cast<u64>(signed_product) ^ static_cast<u64>(signed_remainder);
        d += static_cast<u64>(product >> 64) + n;
        e ^= static_cast<u64>(static_cast<unsigned __int128>(signed_product) >> 64) ^ l;
        f += static_cast<u64>(signed_quotient) + output[2];
        g += b;
        h ^= c;
        i += d;
        j ^= e;
        k += f;
        l ^= a;
    }
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h ^ i ^ j ^ k ^ l;
}

int main() {
    std::array<u8, 128> input{};
    for (std::size_t i = 0; i != input.size(); ++i)
        input[i] = static_cast<u8>(i * 37 + 61);
    for (auto count : {0U, 1U, 7U, 17U, 43U, 120U}) {
        std::array<u8, 128> actual{}, expected{};
        const auto seed = UINT64_C(0xfedcba9876543210) - 31 * count;
        const auto value = reference(seed, 37, expected.data(), input.data(), count);
        if (operand_pressure(seed, 37, actual.data(), input.data(), count) != value ||
            actual != expected) return 1;
    }
    return 0;
}
