// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/elf.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace cross::linker {

struct Format {
    std::string_view name;
    bool elf64;
    bool big_endian;
    std::uint64_t page_size;
    bool traditional;
    std::uint16_t machine{8}; // EM_MIPS
    std::uint32_t required_flags{};
};

// Like the MIPS ELF header, the format name distinguishes the two
// traditional ELF32 ABIs by EF_MIPS_ABI2.
inline constexpr Format mips_n32(std::string_view name, bool big) {
    return Format{name, false, big, 0x10000, true, mips::em_mips, mips::ef_mips_abi2};
}

inline constexpr std::array elf_formats{
    mips_n32("elf32-ntradbigmips", true),
    mips_n32("elf32-ntradlittlemips", false),
    Format{"elf32-littleriscv", false, false, 0x1000, false, 243},
    Format{"elf64-littleriscv", true, false, 0x1000, false, 243},
    Format{"elf64-x86-64", true, false, 0x1000, false, 62},
    Format{"elf64-littleaarch64", true, false, 0x10000, false, 183},
    Format{"elf32-tradbigmips", false, true, 0x10000, true},
    Format{"elf32-tradlittlemips", false, false, 0x10000, true},
    Format{"elf32-bigmips", false, true, 0x1000, false},
    Format{"elf32-littlemips", false, false, 0x1000, false},
    Format{"elf64-tradbigmips", true, true, 0x10000, true},
    Format{"elf64-tradlittlemips", true, false, 0x10000, true},
    Format{"elf64-bigmips", true, true, 0x10000, false},
    Format{"elf64-littlemips", true, false, 0x10000, false},
    Format{"elf32-littlearm", false, false, 0x1000, false, 40},
    Format{"elf32-powerpc", false, true, 0x10000, false, 20},
};

} // namespace cross::linker
