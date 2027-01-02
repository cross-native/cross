// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string_view>

namespace cross::mips {

// The instructions the MIPS backend selects, which name the first entries
// of `TargetInfo::instruction_costs`.
enum class Instruction : std::uint16_t {
#define X(name, mnemonic, ...) name,
#include "target/mips/instructions.def"
#undef X
};

// The operand types of MIPS `instruction` model entries, by
// OperandType::id.
enum class OperandTypeId : std::uint16_t {
    Gpr,
    Fpr32,
    Fpr64,
    Cpr,
    Cpr64,
    Fcc,
    Cp0,
    Cp2,
    Cp2Condition,
    // A hardware register of RDHWR.
    Hwr,
    Fcr,
    Immediate,
    Expression,
    Memory,
    Branch,
    Jump,
    // Release 6: compact branches reaching PC+4 plus 21 or 26 bits of
    // words, and PC-relative operands of 19 bits of words or 18 bits of
    // doublewords from the instruction.
    Branch21,
    Branch26,
    PcRelative19,
    PcRelative18,
    DspAccumulator,
    IndexedMemory,
    VectorRegister,
    VectorControl,
    VectorPrefix,
    VectorMask,
    VectorRotation,
    VectorHalf,
    VectorMemory,
    RspVector,
};

constexpr int rsp_scale(std::string_view mnemonic) {
    switch (mnemonic[1]) {
    case 'b': return 1;
    case 's': return 2;
    case 'l': return 4;
    case 'd': case 'p': case 'u': return 8;
    default: return 16;
    }
}

// Whether LQV or SQV holds the offset, and for any alignment the LRV or
// SRV of the next 16 bytes too.
constexpr bool rsp_vector_reach(std::int64_t offset, bool unaligned) {
    return offset % 16 == 0 && offset >= -1024 && offset <= (unaligned ? 992 : 1008);
}

} // namespace cross::mips
