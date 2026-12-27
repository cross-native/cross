// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_pass.hpp"
#include "middle/mir_transform.hpp"

#include "common/workers.hpp"

#include <atomic>
#include <optional>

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
    case PassId::LoopCanonicalization: return "loop-canonicalization";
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
    case PassId::ArrayBounds: return "array-bounds";
    case PassId::LoopInvariantMotion: return "loop-invariant-motion";
    case PassId::ZeroScan: return "zero-scan";
    case PassId::ShiftCount: return "shift-count";
    case PassId::LoopFill: return "loop-fill";
    case PassId::MemoryVectorization: return "memory-vectorization";
    case PassId::EarlyExitVectorization:
        return "early-exit-vectorization";
    case PassId::CompleteLoopPeeling: return "complete-loop-peeling";
    case PassId::PackedLoopPeeling: return "packed-loop-peeling";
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

// Other passes can duplicate individual expressions without a binding map.
static bool copies_bindings(PassId pass) {
    return pass == PassId::BranchThreading || pass == PassId::CompleteLoopPeeling ||
           pass == PassId::PackedLoopPeeling || pass == PassId::LoopUnrolling || pass == PassId::MemoryVectorization ||
           pass == PassId::EarlyExitVectorization;
}

void FunctionPassManager::add(PassId id, FunctionPass pass) {
    passes_.push_back({id, std::move(pass)});
}

void FunctionPassManager::add_serial(PassId id, FunctionPass pass) {
    passes_.push_back({id, std::move(pass), true});
}

bool FunctionPassManager::run(ManagedModule& module,
                              const PassObserver& observer, unsigned jobs, const FitCache::Passes* reuse) const {
    if (passes_.empty()) return false;
    std::atomic<bool> changed{};
    // Adjacent passes that share only read-only HIR can run as one job per
    // function. Type interning finishes in function order before they resume.
    for (std::size_t first = 0; first < passes_.size();) {
        const bool serial = passes_[first].serial;
        auto last = first + 1;
        while (last < passes_.size() && passes_[last].serial == serial) ++last;
        const auto run = [&](ManagedFunction& function) {
            if (module.settled(function)) return false;
            FunctionAnalysisManager analyses(function);
            bool function_changed = false;
            // An unchanged function has the same debug bindings and copy counts.
            std::optional<DebugCopyCounts> copies;
            for (auto at = first; at < last; ++at) {
                const auto& pass = passes_[at];
                const bool track = !function.debug_bindings.empty() && !copies_bindings(pass.id);
                if (track && !copies) copies = count_debug_copies(function);
                const auto result = pass.run(function, analyses);
                if (result.changed) {
                    if (drops_values_) compact_managed_values(function);
                    function_changed = true;
                    analyses.invalidate(result.preserved);
                    refresh_debug_bindings(function);
                    if (track) lose_copied_variables(function, *copies);
                    copies.reset();
                }
                if (observer) observer(pass.id, function, result);
            }
            return function_changed;
        };
        if (reuse && !observer) {
            if (reuse->cache.run(*reuse, module, jobs, serial, first, run))
                changed.store(true, std::memory_order_relaxed);
        } else {
            run_jobs(module.functions.size(), serial || observer ? 1 : jobs, [&](std::size_t index) {
                if (run(module.functions[index])) changed.store(true, std::memory_order_relaxed);
            });
        }
        first = last;
    }
    return changed.load(std::memory_order_relaxed);
}

} // namespace cross::mir
