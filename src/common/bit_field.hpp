// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/uint128.hpp"

namespace cross {

// Map a byte of the allocation unit (least significant byte first) to
// the field value without needing an integer as wide as the whole unit.
struct BitFieldByte {
    unsigned value_shift;
    unsigned byte_shift;
    std::uint8_t mask;

    BitFieldByte(unsigned width, unsigned offset, std::size_t lane) {
        const auto start = static_cast<unsigned>(lane * 8);
        const auto first = std::max(offset, start);
        const auto end = std::min(offset + width, start + 8);
        value_shift = first - offset;
        byte_shift = first - start;
        mask = first < end ? static_cast<std::uint8_t>(((1U << (end - first)) - 1U) << byte_shift) : 0;
    }

    UInt128 extract(std::uint8_t byte) const {
        if (!mask) return {};
        return shift_left(UInt128{static_cast<unsigned>(byte & mask) >> byte_shift}, value_shift);
    }

    std::uint8_t insert(std::uint8_t byte, UInt128 value) const {
        if (!mask) return byte;
        const auto part = shift_right(value, value_shift).low << byte_shift;
        return static_cast<std::uint8_t>((byte & static_cast<std::uint8_t>(~mask)) | (part & mask));
    }
};

} // namespace cross
