// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Cross contributors
#pragma once

#include "middle/mir.hpp"

#include <bit>
#include <optional>

namespace cross::mir {

// An exact integer-to-binary32 conversion times a constant can use
// one integer product and one rounded conversion. Exclude non-normal
// coefficients and require a normal result for every nonzero input.
struct IntegerScale {
    unsigned factor, precision;
    int shift;
    bool negative;
};

inline std::optional<IntegerScale> integer_scale(unsigned bits, const ManagedValue& coefficient) {
    if (bits > 24 || coefficient.kind != ValueKind::ConstantFloating) return {};
    const auto raw = static_cast<unsigned>(coefficient.integer);
    const auto field = (raw >> 23) & 255;
    if (!field || field + bits > 254) return {};
    const auto sig = (raw & 0x7fffffU) | 0x800000U;
    const auto zeros = static_cast<unsigned>(std::countr_zero(sig));
    const auto precision = bits + 24 - zeros;
    if (precision > 32) return {};
    return IntegerScale{sig >> zeros, precision, int(field + zeros) - 127 - 23, (raw >> 31) != 0};
}

} // namespace cross::mir
