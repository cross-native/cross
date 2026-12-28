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
    TlsDesc = 13, TlsModule = 17, TlsDtpOff = 18, TlsTpOff = 19,
    Copy = 20, GlobDat = 21, JumpSlot = 22, Relative = 23, GotOff = 24,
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
    TlsGotDesc = 90, TlsCall = 91, TlsDescSeq = 92, ThumbTlsCall = 93,
    GotPrel = 96,
    ThumbJump11 = 102,
    ThumbJump8 = 103,
    TlsGd = 104, TlsLdm = 105, TlsLdo = 106, TlsIe = 107, TlsLe = 108,
};

inline std::uint32_t insert_half(std::uint32_t word, std::uint32_t half) {
    return (word & ~0xf0fffU) | ((half & 0xf000) << 4) | (half & 0xfff);
}

// A Thumb-2 field in little-endian memory order, first halfword low.
inline std::uint32_t thumb_half_bits(std::uint32_t value) {
    return ((value >> 12) & 15) | ((value >> 1) & 1024) | ((value & 0x700) << 20) | ((value & 255) << 16);
}

inline std::uint32_t thumb_conditional_bits(std::uint32_t delta) {
    return ((delta >> 10) & 1024) | ((delta >> 12) & 63) | ((delta & 4094) << 15) |
           ((delta & 0x40000) << 11) | ((delta & 0x80000) << 8);
}

inline std::uint32_t thumb_branch_bits(std::uint32_t delta) {
    const auto s = (delta >> 24) & 1;
    const auto j1 = 1 ^ s ^ ((delta >> 23) & 1);
    const auto j2 = 1 ^ s ^ ((delta >> 22) & 1);
    return (s << 10) | ((delta >> 12) & 1023) | (j1 << 29) | (j2 << 27) | ((delta & 4094) << 15);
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
