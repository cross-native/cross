// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/features.hpp"
#include "target/mips/instructions.hpp"

namespace cross::mir {
enum class CastOperation : std::uint8_t;
struct ManagedFunction;
}

namespace cross::hir { class Module; }

namespace cross::mips {

inline bool has_long_conversion(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::Mips3) &&
           !subtarget.has_feature(Feature::SingleFloat) &&
           (subtarget.has_feature(Feature::Fp64) ||
            subtarget.has_feature(Feature::PairedLongConversion));
}

// First positive power of two for which a signed long conversion can
// require emulation. Use the common safe window for other legacy FPUs.
inline unsigned long_conversion_limit(const Subtarget& subtarget, bool to_float) {
    if (!has_long_conversion(subtarget)) return 31;
    if (subtarget.has_feature(Feature::LongConversion55_53)) return to_float ? 55 : 53;
    if (subtarget.has_feature(Feature::LimitedLongConversion)) return 50;
    return 63;
}

// Both rescalings use one transfer to the FPU and one addition to the
// exponent. Compare the extra transfer back to a GPR with materializing
// the floating bias and issuing the multiply.
inline bool prefer_integer_rescaling(const Subtarget& subtarget, bool single) {
    using I = Instruction;
    const auto transfer = subtarget.instruction_cost(single ? I::Mfc1 : I::Dmfc1).issue;
    const auto multiply = subtarget.instruction_cost(single ? I::MulS : I::MulD).issue;
    return transfer + !subtarget.has_feature(Feature::FpuTransferInterlocks) <= multiply + 1;
}

bool expand_scalar_conversions(mir::ManagedFunction& function, const hir::Module& hir,
                               const Subtarget& subtarget);

unsigned scalar_conversion_instructions(const Subtarget& subtarget, mir::CastOperation operation,
                                        unsigned source_bits, unsigned target_bits);

} // namespace cross::mips
