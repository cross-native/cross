// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/aarch64/instructions.hpp"
#include "target/subtarget.hpp"

#include <vector>

namespace cross::aarch64 {

// Native forms for legalization; scalar optimization costs remain undescribed.
inline std::vector<InstructionCostId> integer_operation_instructions(
    const Subtarget&, CostedIntegerOperation operation,
    const IntegerOperationCostQuery& query) {
    if (!query.native_only || (query.bits != 32 && query.bits != 64)) return {};
    using I = Instruction;
    switch (operation) {
    case CostedIntegerOperation::Add: return {I::Add};
    case CostedIntegerOperation::Subtract: return {I::Sub};
    case CostedIntegerOperation::Negate: return {I::Neg};
    case CostedIntegerOperation::ShiftLeft:
        return {query.immediate ? I::Lsl : I::Lslv};
    case CostedIntegerOperation::Multiply: return {I::Mul};
    case CostedIntegerOperation::MultiplyHigh:
        if (query.bits == 64) return {query.is_signed ? I::Smulh : I::Umulh};
        return {};
    case CostedIntegerOperation::Divide:
        return {query.is_signed ? I::Sdiv : I::Udiv};
    }
    return {};
}

// The instructions AArch64 computes a bit operation with: clz, rbit and
// clz, rev, rev16 for 16 bits, and rorv, after a neg of the count for a
// left rotation; none for a population count, which base A64 has no
// general-register instruction for, and for other widths, which MIR widens
// or computes inline.
inline std::vector<InstructionCostId> bit_operation_instructions(
    const Subtarget&, CostedBitOperation operation, unsigned bits) {
    using I = Instruction;
    const bool native = bits == 32 || bits == 64;
    switch (operation) {
    case CostedBitOperation::CountLeadingZeros:
        if (native) return {I::Clz};
        return {};
    case CostedBitOperation::CountTrailingZeros:
        if (native) return {I::Rbit, I::Clz};
        return {};
    case CostedBitOperation::PopulationCount: return {};
    case CostedBitOperation::ByteSwap:
        if (bits == 16) return {I::Rev16};
        if (native) return {I::Rev};
        return {};
    case CostedBitOperation::RotateLeft:
        if (native) return {I::Neg, I::Rorv};
        return {};
    case CostedBitOperation::RotateRight:
        if (native) return {I::Rorv};
        return {};
    }
    return {};
}

// csel chooses between integers of at most 64 bits without a branch, and
// fcsel between f32 or f64 values.
inline std::vector<InstructionCostId> select_instructions(const Subtarget& subtarget,
                                                          const SelectCostQuery& query) {
    if (query.bits == 0 || query.bits > 64) return {};
    if (query.floating) {
        if ((query.bits != 32 && query.bits != 64) || !subtarget.has_feature("fp")) return {};
        return {Instruction::Fcsel};
    }
    return {Instruction::Csel};
}

inline unsigned integer_register_bits(const Subtarget&) { return 64; }

} // namespace cross::aarch64
