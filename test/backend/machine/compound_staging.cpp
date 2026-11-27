// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>
#include <limits>

#if TEST_MS_ABI
#define ABI __attribute__((ms_abi))
#else
#define ABI __attribute__((sysv_abi))
#endif

using u128 = unsigned __int128;

extern "C" {
extern std::uint64_t compound_quads[2][2];
extern std::uint64_t compound_division[2][2];
extern u128 compound_wide_input[2];
extern u128 compound_wide_output[7];
extern long double compound_x87_input[2];
extern long double compound_x87_output[3];
extern std::uint32_t compound_branch_trace[3];

ABI void compound_divide_lanes();
ABI std::uint32_t compound_wide();
ABI std::uint32_t compound_x87();
ABI void compound_predicates(std::uint32_t, double, double, const std::uint32_t*);
ABI std::uintptr_t compound_scan(const std::uint64_t*, std::uintptr_t, std::uint64_t);
}

int main() {
    const auto require = [](bool condition, const char* operation, unsigned lane) {
        if (!condition) std::fprintf(stderr, "%s failed at lane %u\n", operation, lane);
        return condition;
    };
    bool correct = true;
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

    std::uint64_t scan[25];
    for (std::uint64_t i = 0; i < 25; ++i) scan[i] = 3 * i;
    for (unsigned count = 0; count <= 25; ++count) {
        for (unsigned limit = 0; limit < 80; ++limit) {
            unsigned expected = 0;
            while (expected < count && scan[expected] < limit) ++expected;
            correct &= require(compound_scan(scan, count, limit) == expected, "vector early-exit branch", count);
        }
    }
    return correct ? 0 : 1;
}
