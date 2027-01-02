// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>

namespace cross::mips {

enum class IsaMode : std::uint8_t { Standard, Mips16, MicroMips };

// MIPS ELF facts shared by the assembler and the linker: relocation types,
// section types and flags, header flags, and the instruction fields that
// relocations fill.

inline constexpr std::uint16_t em_mips = 8;

inline constexpr std::uint32_t r_mips_none = 0;
inline constexpr std::uint32_t r_mips_16 = 1;
inline constexpr std::uint32_t r_mips_32 = 2;
inline constexpr std::uint32_t r_mips_rel32 = 3;
inline constexpr std::uint32_t r_mips_26 = 4;
inline constexpr std::uint32_t r_mips_hi16 = 5;
inline constexpr std::uint32_t r_mips_lo16 = 6;
inline constexpr std::uint32_t r_mips_gprel16 = 7;
inline constexpr std::uint32_t r_mips_literal = 8;
inline constexpr std::uint32_t r_mips_got16 = 9;
inline constexpr std::uint32_t r_mips_pc16 = 10;
inline constexpr std::uint32_t r_mips_call16 = 11;
inline constexpr std::uint32_t r_mips_gprel32 = 12;
inline constexpr std::uint32_t r_mips_shift5 = 16;
inline constexpr std::uint32_t r_mips_shift6 = 17;
inline constexpr std::uint32_t r_mips_64 = 18;
inline constexpr std::uint32_t r_mips_got_disp = 19;
inline constexpr std::uint32_t r_mips_got_page = 20;
inline constexpr std::uint32_t r_mips_got_ofst = 21;
inline constexpr std::uint32_t r_mips_got_hi16 = 22;
inline constexpr std::uint32_t r_mips_got_lo16 = 23;
inline constexpr std::uint32_t r_mips_sub = 24;
inline constexpr std::uint32_t r_mips_higher = 28;
inline constexpr std::uint32_t r_mips_highest = 29;
inline constexpr std::uint32_t r_mips_call_hi16 = 30;
inline constexpr std::uint32_t r_mips_call_lo16 = 31;
inline constexpr std::uint32_t r_mips_scn_disp = 32;
inline constexpr std::uint32_t r_mips_rel16 = 33;
inline constexpr std::uint32_t r_mips_jalr = 37;
inline constexpr std::uint32_t r_mips_tls_dtpmod32 = 38;
inline constexpr std::uint32_t r_mips_tls_dtprel32 = 39;
inline constexpr std::uint32_t r_mips_tls_dtpmod64 = 40;
inline constexpr std::uint32_t r_mips_tls_dtprel64 = 41;
inline constexpr std::uint32_t r_mips_tls_gd = 42;
inline constexpr std::uint32_t r_mips_tls_ldm = 43;
inline constexpr std::uint32_t r_mips_tls_dtprel_hi16 = 44;
inline constexpr std::uint32_t r_mips_tls_dtprel_lo16 = 45;
inline constexpr std::uint32_t r_mips_tls_gottprel = 46;
inline constexpr std::uint32_t r_mips_tls_tprel32 = 47;
inline constexpr std::uint32_t r_mips_tls_tprel64 = 48;
inline constexpr std::uint32_t r_mips_tls_tprel_hi16 = 49;
inline constexpr std::uint32_t r_mips_tls_tprel_lo16 = 50;
inline constexpr std::uint32_t r_mips_glob_dat = 51;
// Release 6 PC-relative fields.
inline constexpr std::uint32_t r_mips_pc21_s2 = 60;
inline constexpr std::uint32_t r_mips_pc26_s2 = 61;
inline constexpr std::uint32_t r_mips_pc18_s3 = 62;
inline constexpr std::uint32_t r_mips_pc19_s2 = 63;
inline constexpr std::uint32_t r_mips_pchi16 = 64;
inline constexpr std::uint32_t r_mips_pclo16 = 65;
inline constexpr std::uint32_t r_mips_copy = 126;
inline constexpr std::uint32_t r_mips_jump_slot = 127;
inline constexpr std::uint32_t r_mips_pc32 = 248;
inline constexpr std::uint32_t r_mips_eh = 249;
// Cross's own: the displacement of an RSP vector load or store.
inline constexpr std::uint32_t r_mips_rsp_lo7 = 200;

// Compressed instruction relocations. Data relocations use the base ABI.
inline constexpr std::uint32_t r_mips16_26 = 100;
inline constexpr std::uint32_t r_mips16_gprel = 101;
inline constexpr std::uint32_t r_mips16_got16 = 102;
inline constexpr std::uint32_t r_mips16_call16 = 103;
inline constexpr std::uint32_t r_mips16_hi16 = 104;
inline constexpr std::uint32_t r_mips16_lo16 = 105;
inline constexpr std::uint32_t r_mips16_pc16_s1 = 113;

inline constexpr std::uint32_t r_micromips_26_s1 = 133;
inline constexpr std::uint32_t r_micromips_hi16 = 134;
inline constexpr std::uint32_t r_micromips_lo16 = 135;
inline constexpr std::uint32_t r_micromips_gprel16 = 136;
inline constexpr std::uint32_t r_micromips_got16 = 138;
inline constexpr std::uint32_t r_micromips_pc7_s1 = 139;
inline constexpr std::uint32_t r_micromips_pc10_s1 = 140;
inline constexpr std::uint32_t r_micromips_pc16_s1 = 141;
inline constexpr std::uint32_t r_micromips_call16 = 142;
inline constexpr std::uint32_t r_micromips_sub = 150;
inline constexpr std::uint32_t r_micromips_scn_disp = 155;
inline constexpr std::uint32_t r_micromips_jalr = 156;
inline constexpr std::uint32_t r_micromips_hi0_lo16 = 157;
inline constexpr std::uint32_t r_micromips_gprel7_s2 = 172;
inline constexpr std::uint32_t r_micromips_pc23_s2 = 173;
inline constexpr std::uint32_t r_micromips_pc21_s1 = 174;
inline constexpr std::uint32_t r_micromips_pc26_s1 = 175;
inline constexpr std::uint32_t r_micromips_pc18_s3 = 176;
inline constexpr std::uint32_t r_micromips_pc19_s2 = 177;

// For the same calculation in a different instruction field.
struct CompressedRelocation {
    std::uint32_t standard;
    std::uint32_t mips16;
    std::uint32_t micro;
};
inline constexpr CompressedRelocation compressed_relocations[] = {
    {r_mips_hi16, r_mips16_hi16, r_micromips_hi16},
    {r_mips_lo16, r_mips16_lo16, r_micromips_lo16},
    {r_mips_gprel16, r_mips16_gprel, r_micromips_gprel16},
    {r_mips_literal, 0, 137},
    {r_mips_got16, r_mips16_got16, r_micromips_got16},
    {r_mips_call16, r_mips16_call16, r_micromips_call16},
    {r_mips_got_disp, 0, 145},
    {r_mips_got_page, 0, 146},
    {r_mips_got_ofst, 0, 147},
    {r_mips_got_hi16, 0, 148},
    {r_mips_got_lo16, 0, 149},
    {r_mips_sub, 0, r_micromips_sub},
    {r_mips_higher, 0, 151},
    {r_mips_highest, 0, 152},
    {r_mips_call_hi16, 0, 153},
    {r_mips_call_lo16, 0, 154},
    {r_mips_tls_gd, 106, 162},
    {r_mips_tls_ldm, 107, 163},
    {r_mips_tls_dtprel_hi16, 108, 164},
    {r_mips_tls_dtprel_lo16, 109, 165},
    {r_mips_tls_gottprel, 110, 166},
    {r_mips_tls_tprel_hi16, 111, 169},
    {r_mips_tls_tprel_lo16, 112, 170},
};

constexpr IsaMode relocation_mode(std::uint32_t type) {
    if (type >= r_mips16_26 && type <= r_mips16_pc16_s1) return IsaMode::Mips16;
    if (type >= r_micromips_26_s1 && type <= r_micromips_pc19_s2) return IsaMode::MicroMips;
    return IsaMode::Standard;
}

constexpr std::uint32_t standard_relocation(std::uint32_t type) {
    if (relocation_mode(type) != IsaMode::Standard) {
        for (const auto& entry : compressed_relocations) {
            if (entry.mips16 == type || entry.micro == type) return entry.standard;
        }
    }
    return type;
}

constexpr std::uint32_t compressed_relocation(IsaMode mode, std::uint32_t standard) {
    for (const auto& entry : compressed_relocations) {
        if (entry.standard == standard) return mode == IsaMode::Mips16 ? entry.mips16 : entry.micro;
    }
    return 0;
}

inline constexpr std::uint8_t sto_mips16 = 0xf0;
inline constexpr std::uint8_t sto_micromips = 0x80;

constexpr IsaMode symbol_mode(std::uint8_t other) {
    if ((other & sto_mips16) == sto_mips16) return IsaMode::Mips16;
    if (other & sto_micromips) return IsaMode::MicroMips;
    return IsaMode::Standard;
}

constexpr std::uint32_t mips16_extend(std::uint32_t field) {
    return ((field & 0x07e0U) << 16U) | ((field & 0xf800U) << 5U) | (field & 0x1fU);
}
inline constexpr std::uint32_t mips16_extend_mask = mips16_extend(0xffffU);
constexpr std::uint32_t mips16_extended_field(std::uint32_t word) {
    return ((word >> 16U) & 0x07e0U) | ((word >> 5U) & 0xf800U) | (word & 0x1fU);
}

constexpr std::uint32_t mips16_jump_field(std::uint32_t target) {
    return (target & 0xffffU) | ((target & 0x001f0000U) << 5U) |
           ((target & 0x03e00000U) >> 5U);
}

// The thread pointer (UserLocal, which `rdhwr $3, $29` reads) points 0x7000
// past the start of the static TLS block, and DTP-relative offsets count
// from 0x8000 past the start of a module's block, so that signed 16-bit
// offsets reach 64 KiB of TLS.
inline constexpr std::uint64_t tls_tp_offset = 0x7000;
inline constexpr std::uint64_t tls_dtp_offset = 0x8000;
// The gp of a GOT: 0x7ff0 past its start, so that signed 16-bit offsets
// reach 64 KiB of entries.
inline constexpr std::uint64_t got_gp_offset = 0x7ff0;

inline constexpr std::uint32_t sht_mips_reginfo = 0x70000006;
inline constexpr std::uint32_t sht_mips_options = 0x7000000d;
inline constexpr std::uint32_t sht_mips_debug = 0x70000005;
inline constexpr std::uint32_t sht_mips_dwarf = 0x7000001e;
inline constexpr std::uint32_t sht_mips_abiflags = 0x7000002a;
inline constexpr std::uint64_t shf_mips_gprel = 0x10000000;
inline constexpr std::uint64_t shf_mips_nostrip = 0x08000000;
inline constexpr std::uint16_t shn_mips_acommon = 0xff00;
inline constexpr std::uint16_t shn_mips_scommon = 0xff03;
inline constexpr std::uint16_t shn_mips_sundefined = 0xff04;
inline constexpr std::uint32_t pt_mips_reginfo = 0x70000000;
inline constexpr std::uint32_t pt_mips_options = 0x70000002;
inline constexpr std::uint32_t pt_mips_abiflags = 0x70000003;
// The kind of a .MIPS.options descriptor that holds register usage.
inline constexpr std::uint8_t odk_reginfo = 1;

inline constexpr std::uint32_t ef_mips_noreorder = 0x1;
inline constexpr std::uint32_t ef_mips_pic = 0x2;
inline constexpr std::uint32_t ef_mips_cpic = 0x4;
inline constexpr std::uint32_t ef_mips_32bitmode = 0x100;
inline constexpr std::uint32_t ef_mips_fp64 = 0x200;
inline constexpr std::uint32_t ef_mips_nan2008 = 0x400;
inline constexpr std::uint32_t ef_mips_abi2 = 0x20;
inline constexpr std::uint32_t ef_mips_abi = 0x0000f000;
inline constexpr std::uint32_t ef_mips_abi_o32 = 0x1000;
inline constexpr std::uint32_t ef_mips_abi_eabi32 = 0x3000;
inline constexpr std::uint32_t ef_mips_mach_5900 = 0x00920000;
inline constexpr std::uint32_t afl_ext_5900 = 6;
inline constexpr std::uint32_t ef_mips_mach = 0x00ff0000;
inline constexpr std::uint32_t ef_mips_micromips = 0x02000000;
inline constexpr std::uint32_t ef_mips_mips16 = 0x04000000;
inline constexpr std::uint32_t ef_mips_ase = 0x0f000000;
inline constexpr std::uint32_t ef_mips_arch = 0xf0000000;

// Instruction fields: %hi rounds for the sign of the low half, %higher and
// %highest for the signs of the halves below them.
constexpr std::uint32_t high16(std::uint64_t value) {
    return static_cast<std::uint32_t>(((value + 0x8000U) >> 16U) & 0xffffU);
}
constexpr std::uint32_t low16(std::uint64_t value) {
    return static_cast<std::uint32_t>(value & 0xffffU);
}
constexpr std::uint32_t higher16(std::uint64_t value) {
    return static_cast<std::uint32_t>(((value + 0x80008000ULL) >> 32U) & 0xffffU);
}
constexpr std::uint32_t highest16(std::uint64_t value) {
    return static_cast<std::uint32_t>(((value + 0x800080008000ULL) >> 48U) & 0xffffU);
}
// The word index of a jump target within its 256 MiB region.
constexpr std::uint32_t jump26(std::uint64_t target) {
    return static_cast<std::uint32_t>((target >> 2U) & 0x3ffffffU);
}
inline constexpr std::uint32_t jump26_mask = 0x3ffffff;
constexpr std::uint32_t insert_field(std::uint32_t word, std::uint32_t field,
                                     std::uint32_t mask = 0xffffU) {
    return (word & ~mask) | (field & mask);
}

// An RSP vector access counts its signed seven-bit displacement in
// elements, which the format field of its word tells. Addresses are
// modulo the 4096 bytes of data memory.
constexpr int rsp_scale(std::uint32_t word) {
    switch ((word >> 11U) & 31U) {
    case 0: return 1;
    case 1: return 2;
    case 2: return 4;
    case 3: case 6: case 7: return 8;
    default: return 16;
    }
}
inline constexpr std::uint32_t rsp_displacement_mask = 127;
constexpr std::optional<std::uint32_t> rsp_displacement(std::uint32_t word, std::uint64_t address) {
    const auto offset = static_cast<int>(address & 2047U) - static_cast<int>(address & 2048U);
    const auto scale = rsp_scale(word);
    if (offset % scale != 0 || offset < -64 * scale || offset >= 64 * scale) return std::nullopt;
    return static_cast<std::uint32_t>(offset / scale) & rsp_displacement_mask;
}

} // namespace cross::mips
