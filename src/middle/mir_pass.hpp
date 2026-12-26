// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_analysis.hpp"
#include "middle/mir_fit_cache.hpp"

#include <functional>
#include <string_view>
#include <vector>

namespace cross::mir {

enum class PassId : std::uint8_t {
    PromoteScalarSlots,
    DeadStoreElimination,
    CopyPropagation,
    ConstantFolding,
    IntegerSimplification,
    BitwiseValueNarrowing,
    BitwiseCanonicalization,
    BranchFolding,
    BranchThreading,
    ForwardingBlockElimination,
    TailMerging,
    LoopCanonicalization,
    ConditionalReplacement,
    IfConversion,
    RangeTestCombining,
    SelectFactoring,
    RedundantExpressionElimination,
    MemoryValueForwarding,
    PartialRedundancyElimination,
    InductionCoalescing,
    UnitInductionExitSelection,
    NativeInductionViewPromotion,
    AddressInductionStrengthReduction,
    ArrayBounds,
    LoopInvariantMotion,
    LoopFill,
    ShiftCount,
    ZeroScan,
    MemoryVectorization,
    EarlyExitVectorization,
    CompleteLoopPeeling,
    PackedLoopPeeling,
    LoopUnrolling,
    UnitRecurrenceReassociation,
    RecurrenceRebalancing,
    AddressIndexSplitting,
    StraightLineStrengthReduction,
    CodeHoisting,
    CodeSinking,
    DivisionByConstant,
    BitOperationLowering,
    LoopRotation,
    SlpVectorization,
    FloatingSimplification,
    DeadCodeElimination,
};

[[nodiscard]] std::string_view pass_name(PassId pass);
struct PassResult {
    bool changed{};
    PreservedAnalyses preserved{PreservedAnalyses::all()};

    [[nodiscard]] static constexpr PassResult unchanged() { return {}; }
    [[nodiscard]] static constexpr PassResult changed_cfg() {
        return {true, PreservedAnalyses::none()};
    }
    [[nodiscard]] static constexpr PassResult changed_values() {
        return {true, PreservedAnalyses::cfg()};
    }
};

using FunctionPass =
    std::function<PassResult(ManagedFunction&, FunctionAnalysisManager&)>;
using PassObserver =
    std::function<void(PassId, const ManagedFunction&, const PassResult&)>;

class FunctionPassManager {
public:
    FunctionPassManager() = default;
    // Passes leave the values they take out of a block to dead code
    // elimination. Without it, drop them after each pass.
    explicit FunctionPassManager(const CompilerOptions& options) : drops_values_(!options.tree_dce) {}
    void add(PassId id, FunctionPass pass);
    // This pass may intern types in the compilation group's HIR.
    void add_serial(PassId id, FunctionPass pass);
    [[nodiscard]] bool empty() const { return passes_.empty(); }
    [[nodiscard]] bool run(ManagedModule& module,
                           const PassObserver& observer = {},
                           unsigned jobs = 1, const FitCache::Passes* reuse = nullptr) const;

private:
    struct Entry {
        PassId id;
        FunctionPass run;
        bool serial{};
    };
    std::vector<Entry> passes_;
    bool drops_values_{};
};

} // namespace cross::mir
