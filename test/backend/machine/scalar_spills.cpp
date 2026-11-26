// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

using u64 = std::uint64_t;

#if TEST_MS_ABI
#define ABI [[gnu::ms_abi]]
#else
#define ABI [[gnu::sysv_abi]]
#endif
extern "C" ABI double scalar_spill_pressure(u64*, const u64*, const double*,
                                           std::size_t, u64);
extern "C" ABI u64 scalar_spill_dispatch(u64, const u64*);
extern "C" ABI std::int64_t scalar_spill_compare_cast(std::int64_t, std::int64_t,
    std::int16_t, std::int16_t, double, double);
extern "C" ABI double scalar_spill_float_select(double, double, double, double);
extern "C" ABI double scalar_spill_contract(double, double, double);
extern "C" ABI u64 scalar_spill_unsigned_roundtrip(u64);

static u64 mix(u64 value) {
    return (value ^ (value >> 21)) * UINT64_C(0xbf58476d1ce4e5b9);
}

extern "C" [[gnu::sysv_abi]] u64 scalar_spill_clobber(u64 value) {
    asm volatile("pxor %%xmm0, %%xmm0\n\t"
                 "pxor %%xmm1, %%xmm1\n\t"
                 "pxor %%xmm2, %%xmm2\n\t"
                 "pxor %%xmm3, %%xmm3\n\t"
                 "pxor %%xmm4, %%xmm4\n\t"
                 "pxor %%xmm5, %%xmm5\n\t"
                 "pxor %%xmm6, %%xmm6\n\t"
                 "pxor %%xmm7, %%xmm7\n\t"
                 "pxor %%xmm8, %%xmm8\n\t"
                 "pxor %%xmm9, %%xmm9\n\t"
                 "pxor %%xmm10, %%xmm10\n\t"
                 "pxor %%xmm11, %%xmm11\n\t"
                 "pxor %%xmm12, %%xmm12\n\t"
                 "pxor %%xmm13, %%xmm13\n\t"
                 "pxor %%xmm14, %%xmm14\n\t"
                 "pxor %%xmm15, %%xmm15"
                 ::: "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
                     "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
    return mix(value);
}

static double reference(u64* output, const u64* input, const double* weights,
                        std::size_t rounds, u64 seed) {
    u64 a = seed, b = seed ^ 0x73, c = seed + 11;
    double x = weights[0], y = weights[1], z = weights[2];
    for (std::size_t n = 0; n < rounds; ++n) {
        const auto next = mix(input[(n + b) & 15] + a);
        output[n] = next ^ a ^ b ^ c;
        a = b;
        b = c;
        c = next;
        const auto prior = x;
        x = y;
        y = z;
        z = prior + static_cast<double>(next & 15);
    }
    return x + y + z + static_cast<double>((a ^ b ^ c) & 255);
}

int main() {
    std::array<u64, 16> input{};
    for (std::size_t i = 0; i < input.size(); ++i) input[i] = mix(13 * i + 71);
    const std::array<double, 3> weights{2.25, 3.5, 7.75};
    for (std::size_t count : {0, 1, 2, 7, 31, 64}) {
        std::array<u64, 64> actual{}, expected{};
        const u64 seed = mix(13 + count);
        const auto want = reference(expected.data(), input.data(), weights.data(), count, seed);
        if (scalar_spill_pressure(actual.data(), input.data(), weights.data(), count, seed) != want ||
            actual != expected) return 1;
        for (const auto value : {seed & ~u64{1}, seed | u64{1}}) {
            const auto data = input[(value >> 1) & 15];
            if (scalar_spill_dispatch(value, input.data()) !=
                (value & 1 ? value ^ data : value + data)) return 2;
        }
    }
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    if (scalar_spill_compare_cast(-7, 2, -301, 53, 1.5, 1.5) != 65536 - 301 ||
        scalar_spill_compare_cast(9, -5, -301, 53, nan, nan) != 53 ||
        scalar_spill_compare_cast(9, 9, -301, 53, 0.0, -0.0) != 65536 + 53) return 3;
    const auto rounded = 1.0 + 0x1p-30;
    if (scalar_spill_float_select(2.0, 4.0, rounded, -7.25) != 1.0 ||
        scalar_spill_float_select(nan, 4.0, rounded, -7.25) != -7.25 ||
        scalar_spill_float_select(4.0, 2.0, rounded, -7.25) != -7.25) return 4;
#if TEST_CONTRACT
    if (scalar_spill_contract(1 + 0x1p-27, 1 - 0x1p-27, -1.0) != -0x1p-54) return 5;
#endif
    for (const auto value : {u64{17}, (u64{1} << 63) + 4096}) {
        if (scalar_spill_unsigned_roundtrip(value) != value) return 6;
    }
    return 0;
}
