// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace cross::riscv {

inline constexpr unsigned em_riscv = 243;
inline constexpr unsigned attributes_type = 0x70000003;
enum Reloc : std::uint32_t {
    None, Abs32, Abs64, Relative, Copy, JumpSlot, DtpMod32, DtpMod64,
    DtpRel32, DtpRel64, TpRel32, TpRel64, TlsDesc,
    Branch = 16, Jal, Call, CallPlt, GotHi, TlsGotHi, TlsGdHi, PcHi, PcLoI, PcLoS,
    Hi, LoI, LoS, TpHi, TpLoI, TpLoS, TpAdd, Add8, Add16, Add32, Add64,
    Sub8, Sub16, Sub32, Sub64, GotPc32, Align = 43, CBranch, CJump, CLui,
    GpI, GpS, TpI, TpS, Relax, Sub6, Set6, Set8, Set16, Set32, Pc32, IRelative,
    Plt32, SetLeb, SubLeb, DescHi, DescLoad, DescAdd, DescCall
};

inline constexpr std::uint32_t branch_bits(std::uint32_t n) {
    return (n & 0x1000) << 19 | (n & 0x7e0) << 20 | (n & 30) << 7 | (n & 0x800) >> 4;
}

inline constexpr std::uint32_t jump_bits(std::uint32_t n) {
    return (n & 0x100000) << 11 | (n & 0x7fe) << 20 | (n & 0x800) << 9 | (n & 0xff000);
}

inline constexpr std::uint32_t compact_jump_bits(std::uint32_t n) {
    return (n & 2048) << 1 | (n & 16) << 7 | (n & 768) << 1 | (n & 1024) >> 2 |
           (n & 64) << 1 | (n & 128) >> 1 | (n & 14) << 2 | (n & 32) >> 3;
}

inline constexpr std::uint32_t compact_branch_bits(std::uint32_t n) {
    return (n & 256) << 4 | (n & 24) << 7 | (n & 192) >> 1 | (n & 6) << 2 | (n & 32) >> 3;
}

inline constexpr bool fits(std::int64_t value, unsigned bits) {
    const auto half = std::int64_t{1} << (bits - 1);
    return value >= -half && value < half;
}

} // namespace cross::riscv
