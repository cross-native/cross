// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"

#include <cstdint>
#include <string_view>

namespace cross::mips {

enum class Feature : std::uint16_t {
#define X(name, spelling) name,
#include "target/mips/features.def"
#undef X
    Count,
};

[[nodiscard]] constexpr TargetFeatureId feature_id(Feature feature) {
    return TargetFeatureId{feature};
}

[[nodiscard]] constexpr std::string_view feature_name(Feature feature) {
    switch (feature) {
#define X(name, spelling) case Feature::name: return spelling;
#include "target/mips/features.def"
#undef X
    case Feature::Count: break;
    }
    return {};
}

// The new MIPS object conventions use RELA, a common GPR spelling and
// a function-relative GOT setup at either address width.
enum class ElfAbiTag : std::uint8_t { Default, Eabi32, N32 };

inline ElfAbiTag elf_abi_tag(const AbiEntry& abi) {
    if (abi.elf_abi_tag == "n32") return ElfAbiTag::N32;
    if (abi.elf_abi_tag == "eabi32") return ElfAbiTag::Eabi32;
    return ElfAbiTag::Default;
}

inline bool new_abi(const Subtarget& cpu) {
    return cpu.abi_info().address_bits == 64 || elf_abi_tag(cpu.abi_info()) == ElfAbiTag::N32;
}

// The ABI bank can use words even on a CPU that has doubleword GPRs.
inline unsigned abi_gpr_bits(const AbiEntry& abi) {
    for (const auto& bank : abi.banks) {
        if (bank.register_class == "integer" && bank.register_bits != 0) return bank.register_bits;
    }
    return abi.address_bits;
}

inline bool fp64a(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::Fp64) &&
           abi_gpr_bits(subtarget.abi_info()) == 32 &&
           !subtarget.has_feature(Feature::OddSpreg);
}

// With word GPRs a doubleword can cross banks as two word transfers.
inline bool odd_double_fprs(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::Fp64) &&
           (!fp64a(subtarget) || subtarget.has_feature(Feature::Mips3));
}

inline bool odd_single_fprs(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::HardFloat) &&
           (subtarget.has_feature(Feature::Fp64) ? !fp64a(subtarget) :
            subtarget.has_feature(Feature::OddSpreg) && !subtarget.has_feature(Feature::Fpxx));
}

} // namespace cross::mips
