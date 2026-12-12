// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

namespace cross::machine {

// Bits at and above `zero` are zero. Bits at and above `sign - 1`
// are copies of that bit. 65 means unknown.
struct KnownExtension {
    unsigned zero{65};
    unsigned sign{65};

    static KnownExtension constant(std::uint64_t bits) {
        const auto width = static_cast<unsigned>(std::bit_width(bits));
        const auto magnitude = width == 64 ? ~bits : bits;
        return {width, 1U + static_cast<unsigned>(std::bit_width(magnitude))};
    }

    // AND needs zeros on either side, OR and XOR on both. All three
    // preserve a run of equal high bits shared by both operands.
    static KnownExtension bitwise(KnownExtension left, KnownExtension right, bool is_and) {
        const auto zeros = is_and ? std::min(left.zero, right.zero)
                                  : std::max(left.zero, right.zero);
        return {zeros, std::min(zeros + 1, std::max(left.sign, right.sign))};
    }
};

} // namespace cross::machine
