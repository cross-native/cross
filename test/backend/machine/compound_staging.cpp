// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>

#if TEST_MS_ABI
#define ABI __attribute__((ms_abi))
#else
#define ABI __attribute__((sysv_abi))
#endif

using u128 = unsigned __int128;

using Quad = std::uint32_t[4];

extern "C" {
ABI const Quad *compound_nonzero(const Quad *);
ABI const Quad *compound_at_most(const Quad *, const Quad *);
ABI unsigned compound_mask(const Quad *, const Quad *, Quad *, unsigned *);
ABI unsigned compound_or_fold(const unsigned *, unsigned *);
extern std::uint64_t compound_quads[2][2];
extern std::uint64_t compound_division[2][2];
extern u128 compound_wide_input[2];
extern u128 compound_wide_output[7];
extern long double compound_x87_input[2];
extern long double compound_x87_output[3];
extern std::uint32_t compound_branch_trace[3];
extern std::uint64_t compound_scan_values[25];

extern u128 compound_control_output[6];
extern unsigned compound_shift_count;
extern std::uint64_t compound_vector_output[2][2];
extern std::uint64_t compound_quad_float[2][2];
ABI std::uint32_t compound_wide_control();
ABI void compound_vector_forms(std::uintptr_t);
ABI std::int64_t compound_widen(const std::int32_t*, std::uintptr_t);
ABI std::uint64_t compound_blend(const std::uint64_t*, std::uintptr_t);
ABI std::uint32_t compound_wide_float();
ABI void compound_divide_lanes();
ABI std::uint32_t compound_wide();
ABI std::uint32_t compound_x87();
ABI void compound_predicates(std::uint32_t, double, double, const std::uint32_t*);
ABI std::uintptr_t compound_scan(std::uintptr_t, std::uint64_t);
}

int main() {
    const auto require = [](bool condition, const char* operation, unsigned lane) {
        if (!condition) std::fprintf(stderr, "%s failed at lane %u\n", operation, lane);
        return condition;
    };
    bool correct = true;
    alignas(16) Quad groups[5]{}, saved{};
    alignas(16) unsigned words[256]{};
    unsigned flag = 0;
    correct &= require(compound_or_fold(words, &flag) == 9, "empty fold", 0);
    words[255] = 1;
    flag = 0;
    correct &= require(!compound_or_fold(words, &flag), "nonempty fold", 0);
    for (unsigned i = 0; i < 4; ++i) {
        groups[i][i] = 1;
        correct &= require(compound_nonzero(groups) == groups + i, "nonzero", i);
        correct &= require(!compound_mask(groups + i, groups + 4, &saved, &flag), "mask", i);
        for (unsigned j = 0; j < 4; ++j)
            correct &= require(saved[j] == (i == j ? 0U : ~0U), "saved mask", j);
        groups[i][i] = 0;
    }
    for (unsigned i = 0; i < 4; ++i) {
        for (auto &lane : groups[i]) lane = 0x80000000U;
        correct &= require(compound_at_most(groups, groups + 4) == groups + i + 1, "at most", i);
    }
    correct &= require(compound_mask(groups, groups + 4, &saved, &flag) == 8, "no matches", 0);
    compound_quads[0][0] = 0x8000000000000000ULL;
    compound_quads[1][0] = 7;
    compound_quads[0][1] = 3;
    compound_quads[1][1] = 0xffffffffffffffffULL;
    compound_divide_lanes();
    for (unsigned lane = 0; lane < 2; ++lane) {
        correct &= require(compound_division[0][lane] == compound_quads[0][lane] / compound_quads[1][lane] &&
                           compound_division[1][lane] == compound_quads[0][lane] % compound_quads[1][lane],
                           "vector quotient and remainder", lane);
    }

    const u128 x = (u128(15) << 64) + UINT64_MAX;
    const u128 y = (u128(7) << 64) + 3;
    compound_wide_input[0] = x;
    compound_wide_input[1] = y;
    correct &= require(compound_wide() == 2, "wide inequality", 0);
    const u128 expected_wide[] = {x + y, x - y, x * y, ~x, -y, x | y, x & y};
    for (unsigned i = 0; i < 7; ++i)
        correct &= require(compound_wide_output[i] == expected_wide[i], "wide integer arithmetic", i);
    compound_wide_input[0] = compound_wide_input[1] = 0;
    correct &= require(compound_wide() == 5, "wide equality and zero", 0);

    compound_x87_input[0] = -81.0L;
    compound_x87_input[1] = 2.0L;
    correct &= require(compound_x87() == 6 && compound_x87_output[0] == 9.0L, "x87 ordered comparison", 0);
    correct &= require(compound_x87_output[1] == -81.0L && compound_x87_output[2] == 2.0L, "x87 min and max", 0);
    compound_x87_input[0] = -0.0L;
    compound_x87_input[1] = 0.0L;
    correct &= require(compound_x87() == 9 && compound_x87_output[0] == 0.0L, "x87 signed zero", 0);

    const std::uint32_t limits[] = {0, 0, 0, 10};
    compound_predicates(16, 2.5, -1.0, limits);
    correct &= require(!compound_branch_trace[0] && !compound_branch_trace[1] && !compound_branch_trace[2],
                       "false branch predicates", 0);
    compound_predicates(8, -1.0, 2.5, limits);
    correct &= require(compound_branch_trace[0] && compound_branch_trace[1] && compound_branch_trace[2],
                       "true branch predicates", 0);

    auto& scan = compound_scan_values;
    for (std::uint64_t i = 0; i < 25; ++i) scan[i] = 3 * i;
    for (unsigned count = 0; count <= 25; ++count) {
        for (unsigned limit = 0; limit < 80; ++limit) {
            unsigned expected = 0;
            while (expected < count && scan[expected] < limit) ++expected;
            correct &= require(compound_scan(count, limit) == expected, "vector early-exit branch", count);
        }
    }
    const u128 sign_bit = u128(1) << 127;
    using i128 = __int128;
    const u128 pairs[][2] = {
        {sign_bit + 12, (u128(1) << 64) + 7},
        {u128(1) << 64, (u128(1) << 64) + 1},
        {sign_bit - 1, sign_bit + 1},
        {15, 15},
    };
    for (const auto& [left, right] : pairs) {
        const auto sl = static_cast<i128>(left);
        const auto sr = static_cast<i128>(right);
        compound_wide_input[0] = left;
        compound_wide_input[1] = right;
        for (const auto count : {0u, 1u, 63u, 64u, 65u, 127u}) {
            compound_shift_count = count;
            const auto comparison = unsigned(left < right) + 2 * unsigned(left >= right) +
                                    4 * unsigned(sl <= sr) + 8 * unsigned(sl > sr);
            correct &= require(compound_wide_control() == comparison, "wide ordering", count);
            const u128 expected[] = {left / right, left % right,
                static_cast<u128>(sl / sr), static_cast<u128>(sl % sr),
                left << count, static_cast<u128>(sl >> count)};
            for (unsigned i = 0; i < 6; ++i)
                correct &= require(compound_control_output[i] == expected[i], "wide control", i);
        }
    }

    compound_quads[0][0] = 9;
    compound_quads[0][1] = UINT64_C(1) << 33;
    compound_quads[1][0] = UINT64_C(1) << 63;
    compound_quads[1][1] = 1;
    for (unsigned index = 0; index != 2; ++index) {
        compound_vector_forms(index);
        for (unsigned lane = 0; lane != 2; ++lane) {
            const auto left = compound_quads[index][lane];
            const auto right = compound_quads[index ^ 1][lane];
            correct &= require(compound_vector_output[0][lane] == left * right &&
                               compound_vector_output[1][lane] == (~left ^ -right),
                               "vector multiply and unary operations", lane);
        }
    }

    std::uint64_t blend_input[39];
    std::uint64_t blend_sum = 0;
    for (unsigned i = 0; i < 39; ++i) {
        const auto lane = (std::uint64_t(i % 2) << 63) + i;
        blend_input[i] = lane;
        blend_sum += i % 2 ? ~lane : 5 * lane;
    }
    correct &= require(compound_blend(blend_input, 39) == blend_sum, "vector select", 0);

    std::int32_t widen_input[39];
    std::int64_t widen_sum = 0;
    for (unsigned i = 0; i < 39; ++i) {
        widen_input[i] = i % 2 ? INT32_MAX : INT32_MIN + static_cast<int>(i);
        widen_sum += widen_input[i];
    }
    correct &= require(compound_widen(widen_input, 39) == widen_sum, "vector lane widening", 0);

    // Binary128 encodings for 9 and 4.5. Use the independent C++ harness
    // to write the bits so every floating operation runs in native code.
    compound_quad_float[0][0] = 0;
    compound_quad_float[0][1] = UINT64_C(0x4002200000000000);
    compound_quad_float[1][0] = 0;
    compound_quad_float[1][1] = UINT64_C(0x4001200000000000);
    compound_x87_input[0] = -1.0L;
    compound_wide_input[1] = 3;
    correct &= require(compound_wide_float() == 1023, "binary128 arithmetic and x87 conversions", 0);
    return correct ? 0 : 1;
}
