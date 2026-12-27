// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>

namespace cross::arm {

inline constexpr std::uint16_t em_arm = 40;
inline constexpr std::uint32_t eabi5 = 0x05000000, sht_attributes = 0x70000003;

enum Relocation : std::uint32_t {
    None = 0,
    Pc24 = 1,
    Abs32 = 2,
    Rel32 = 3,
    Abs16 = 5,
    Abs8 = 8,
    ThumbCall = 10,
    BasePrel = 25,
    GotBrel = 26,
    Plt32 = 27,
    Call = 28,
    Jump24 = 29,
    ThumbJump24 = 30,
    Target1 = 38,
    V4Bx = 40,
    Target2 = 41,
    Prel31 = 42,
    Movw = 43,
    Movt = 44,
    MovwPrel = 45,
    MovtPrel = 46,
    ThumbMovw = 47,
    ThumbMovt = 48,
    ThumbMovwPrel = 49,
    ThumbMovtPrel = 50,
    ThumbJump19 = 51,
    ThumbPc12 = 54,
    Abs32NoI = 55,
    Rel32NoI = 56,
    GotPrel = 96,
    ThumbJump11 = 102,
    ThumbJump8 = 103,
};

inline std::uint32_t insert_half(std::uint32_t word, std::uint32_t half) {
    return (word & ~0xf0fffU) | ((half & 0xf000) << 4) | (half & 0xfff);
}

inline std::uint32_t read_word(std::span<const std::uint8_t> data) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < data.size(); ++i) result |= std::uint32_t(data[i]) << (8 * i);
    return result;
}

inline void write_word(std::span<std::uint8_t> data, std::uint32_t word) {
    for (auto& byte : data) {
        byte = static_cast<std::uint8_t>(word);
        word >>= 8;
    }
}

} // namespace cross::arm
