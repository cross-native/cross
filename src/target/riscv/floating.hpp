// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <limits>

namespace cross::riscv {

// Zfa's five-bit constant table. Entry 1 depends on the destination format.
inline constexpr std::array<double, 32> fli_values{
    -1, 0, 0x1p-16, 0x1p-15, 0x1p-8, 0x1p-7, .0625, .125, .25, .3125, .375, .4375, .5, .625,
    .75, .875, 1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 8, 16, 128, 256, 32768, 65536,
    std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};

inline constexpr double fli_value(unsigned i, char format) {
    if (i != 1) return fli_values[i];
    return format == 'h' ? 0x1p-14 : format == 's' ? 0x1p-126 : 0x1p-1022;
}

} // namespace cross::riscv
