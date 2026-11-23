// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_pass.hpp"

#include <utility>

namespace cross::mir {

std::string_view pass_name(PassId pass) {
    switch (pass) {
    case PassId::PromoteScalarSlots: return "promote-scalar-slots";
    case PassId::DeadStoreElimination: return "dead-store-elimination";
    case PassId::CopyPropagation: return "copy-propagation";
    case PassId::ConstantFolding: return "constant-folding";
    case PassId::IntegerSimplification: return "integer-simplification";
    case PassId::BitwiseValueNarrowing:
        return "bitwise-value-narrowing";
    case PassId::BitwiseCanonicalization:
        return "bitwise-canonicalization";
    case PassId::BranchFolding: return "branch-folding";
    case PassId::BranchThreading: return "branch-threading";
    case PassId::ForwardingBlockElimination:
        return "forwarding-block-elimination";
    case PassId::TailMerging: return "tail-merging";
    case PassId::ConditionalReplacement: return "conditional-replacement";
    case PassId::IfConversion: return "if-conversion";
    case PassId::RangeTestCombining: return "range-test-combining";
    case PassId::SelectFactoring: return "select-factoring";
    case PassId::RedundantExpressionElimination:
        return "redundant-expression-elimination";
    case PassId::MemoryValueForwarding: return "memory-value-forwarding";
    case PassId::PartialRedundancyElimination:
        return "partial-redundancy-elimination";
    case PassId::InductionCoalescing: return "induction-coalescing";
    case PassId::UnitInductionExitSelection:
        return "unit-induction-exit-selection";
    case PassId::NativeInductionViewPromotion:
        return "native-induction-view-promotion";
    case PassId::AddressInductionStrengthReduction:
        return "address-induction-strength-reduction";
    case PassId::LoopInvariantMotion: return "loop-invariant-motion";
    case PassId::MemoryVectorization: return "memory-vectorization";
    case PassId::ReductionVectorization: return "reduction-vectorization";
    case PassId::EarlyExitVectorization:
        return "early-exit-vectorization";
    case PassId::CompleteLoopPeeling: return "complete-loop-peeling";
    case PassId::LoopUnrolling: return "loop-unrolling";
    case PassId::UnitRecurrenceReassociation:
        return "unit-recurrence-reassociation";
    case PassId::RecurrenceRebalancing: return "recurrence-rebalancing";
    case PassId::AddressIndexSplitting: return "address-index-splitting";
    case PassId::StraightLineStrengthReduction:
        return "straight-line-strength-reduction";
    case PassId::CodeHoisting: return "code-hoisting";
    case PassId::CodeSinking: return "code-sinking";
    case PassId::DivisionByConstant: return "division-by-constant";
    case PassId::BitOperationLowering: return "bit-operation-lowering";
    case PassId::LoopRotation: return "loop-rotation";
    case PassId::SlpVectorization: return "slp-vectorization";
    case PassId::FloatingSimplification: return "floating-simplification";
    case PassId::DeadCodeElimination: return "dead-code-elimination";
    }
    return "unknown-mir-pass";
}

bool copies_code(PassId pass, std::size_t blocks_before, std::size_t blocks_after) {
    switch (pass) {
    case PassId::CompleteLoopPeeling:
    case PassId::BranchThreading:
    case PassId::MemoryVectorization:
    case PassId::EarlyExitVectorization:
        return true;
    // These report every run as a change.
    case PassId::LoopUnrolling:
    case PassId::ReductionVectorization:
        return blocks_after > blocks_before;
    default:
        return false;
    }
}

void FunctionPassManager::add(PassId id, FunctionPass pass) {
    passes_.push_back({id, std::move(pass)});
}

bool FunctionPassManager::run(ManagedModule& module,
                              const PassObserver& observer) const {
    bool changed = false;
    for (auto& function : module.functions) {
        FunctionAnalysisManager analyses(function);
        for (const auto& pass : passes_) {
            const auto copies = count_debug_copies(function);
            const auto blocks = function.blocks.size();
            const auto result = pass.run(function, analyses);
            if (result.changed) {
                changed = true;
                analyses.invalidate(result.preserved);
                refresh_debug_bindings(function);
                lose_copied_variables(function, copies);
                if (!function.debug_bindings.empty() &&
                    copies_code(pass.id, blocks, function.blocks.size()))
                    lose_debug_values(function);
            }
            if (observer) observer(pass.id, function, result);
        }
    }
    return changed;
}

} // namespace cross::mir
