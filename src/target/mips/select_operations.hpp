// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/bit_operations.hpp"
#include "target/mips/features.hpp"
#include "target/mips/instructions.hpp"
#include "target/subtarget.hpp"

#include <vector>

namespace cross::mips {

// The instructions MIPS selects with under the conditional-move feature:
// MOVN for an integer of at most 32 bits; for an f32 or f64, which MIPS IV,
// MIPS32, and MIPS64 FPUs select, MOVT.fmt after a C.cond.fmt comparison of
// the selected type or MOVN.fmt on a boolean. Release 6 selects an integer
// as wide as its registers with SELEQZ, SELNEZ, and OR, and a floating
// value with SEL.fmt on a comparison's result or, after MTC1, a boolean,
// and MOV.fmt. None where it branches.
inline std::vector<InstructionCostId> conditional_select_instructions(
    const Subtarget& subtarget, const SelectCostQuery& query) {
    using I = Instruction;
    if (release6(subtarget)) {
        const bool single = query.bits == 32;
        if (!query.floating) {
            const auto bits = subtarget.has_feature(Feature::Mips3) ? 64U : 32U;
            if (query.bits == 0 || query.bits > bits) return {};
            return {I::Seleqz, I::Selnez, I::Or};
        }
        if ((!single && query.bits != 64) || !subtarget.has_feature(Feature::HardFloat) ||
            (!single && subtarget.has_feature(Feature::SingleFloat))) {
            return {};
        }
        if (query.floating_comparison) {
            return {single ? I::SelS : I::SelD, single ? I::MovS : I::MovD};
        }
        return {I::Mtc1, single ? I::SelS : I::SelD, single ? I::MovS : I::MovD};
    }
    if (!subtarget.has_feature(Feature::CondMove)) return {};
    if (!query.floating) {
        if (query.bits == 0 || query.bits > 32) return {};
        return {I::Movn};
    }
    const bool single = query.bits == 32;
    if ((!single && query.bits != 64) ||
        !subtarget.has_feature(Feature::HardFloat) ||
        (!single && subtarget.has_feature(Feature::SingleFloat)) ||
        (!subtarget.has_feature(Feature::Mips4) &&
         !subtarget.has_feature(Feature::Mips32) &&
         !subtarget.has_feature(Feature::Mips64))) {
        return {};
    }
    if (query.floating_comparison) return {single ? I::MovtS : I::MovtD};
    return {single ? I::MovnS : I::MovnD};
}

// Whether the backend selects an integer of `bits` without a branch: MOVN
// or MOVZ, or on Release 6 SELEQZ and SELNEZ.
inline bool selects_integer_without_branch(const Subtarget& subtarget,
                                           unsigned bits) {
    return (bits <= 32 && subtarget.has_feature(Feature::CondMove) &&
            subtarget.has_instruction(Instruction::Movn)) ||
           (release6(subtarget) &&
            !conditional_select_instructions(subtarget, {bits, false, false})
                 .empty());
}

// The instructions a select adds without a branch: a conditional select,
// or, for an integer no wider than a register where the CPU has none,
// f ^ ((t ^ f) & -c), whose t ^ f folds for encodable constants, where
// that costs less by the -mtune latencies than the branch and delay slot
// that the select otherwise needs. None where it branches.
inline std::vector<InstructionCostId> select_instructions(
    const Subtarget& subtarget, const SelectCostQuery& query) {
    using I = Instruction;
    auto selected = conditional_select_instructions(subtarget, query);
    const auto bits = subtarget.has_feature(Feature::Mips3) ? 64U : 32U;
    if (!selected.empty() || query.floating || query.bits == 0 ||
        query.bits > bits) {
        return selected;
    }
    std::vector<InstructionCostId> masked{I::Subu, I::Xor, I::And, I::Xor};
    if (query.constant_operands) masked = {I::Subu, I::And, I::Xor};
    unsigned latency{};
    for (const auto instruction : masked) latency += subtarget.latency(instruction);
    if (latency < subtarget.latency(I::Beq) + subtarget.latency(I::Nop)) {
        return masked;
    }
    return {};
}

} // namespace cross::mips
