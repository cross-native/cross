// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace cross::mir {

// A loop whose exit test an exact evaluation of its header recurrences
// decides, to be replaced by one copy of its body per iteration.
struct CompletePeel {
    BlockId header;
    BlockId preheader;
    BlockId latch;
    BlockId exiting;
    BlockId exit;
    // The loop's blocks in function order.
    std::vector<BlockId> blocks;
    // How often the latch branches back to the header; for a bounded loop,
    // how often it can.
    unsigned backedges{};
    // The exit test reads what the recurrences do not decide: every pass
    // keeps it until the bound proves which edge can continue.
    bool bounded{};
    // A bounded loop's exit that other blocks also reach needs a block of
    // its own on the exit edge before the loop is peeled.
    bool dedicate_exit{};
    std::vector<std::pair<BlockId, BlockId>> early;
    bool discounted{};
    bool share_floating{};
    // An extent with several exits decides the final backedge, even if
    // either successor of the last header can still leave the loop.
    bool keep_last_test{};
    // Operations that the copies keep beyond the loop's own.
    std::size_t growth{};
};

void peel_single_iteration_remainders(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CompletePeel> remainders);

std::optional<CompletePeel> plan_complete_peel(
    const ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const ConstantObjects* objects, bool folds, bool forwards,
    const DominatorTree& dominators,
    const std::vector<std::optional<BlockId>>& definitions,
    const CanonicalLoop& loop, unsigned limit, unsigned times,
    bool extent_bounds, DominatingEdgeIndex& edges, bool specialize = false,
    bool exact_linear = false, bool nested = false);

// The new copies occupy their old header's position. Original block IDs
// stay valid until all the disjoint replacements have been laid out.
struct PeelLayout {
    explicit PeelLayout(std::size_t blocks) : copies(blocks), removed(blocks) {}
    std::vector<std::vector<BlockId>> copies;
    std::vector<bool> removed;

    std::vector<BlockId> order() const {
        std::vector<BlockId> result;
        for (std::uint32_t i = 0; i < copies.size(); ++i) {
            result.insert(result.end(), copies[i].begin(), copies[i].end());
            if (!removed[i]) result.push_back(BlockId{i});
        }
        for (std::uint32_t i = 0; i < removed.size(); ++i)
            if (removed[i]) result.push_back(BlockId{i});
        return result;
    }
};

std::pair<unsigned, unsigned> peel_completely(ManagedFunction& function,
                     const hir::Module& hir_module, const CompletePeel& peel,
                     PeelLayout* batch = nullptr, const UseLists* uses = nullptr,
                     bool locate_copies = false, std::vector<BlockId>* origins = nullptr);

bool fold_copy_index_offsets(ManagedFunction& function, const hir::Module& module,
                             BlockId copy);

unsigned packed_peel_lanes(const ManagedFunction& function, const hir::Module& module,
                           const CanonicalLoop& loop, const VectorWidthEntry& width);

bool packed_peel_shape(const ManagedFunction& function, const CompletePeel& peel);

enum class ScalarPeelPhase { Only, BeforePacking, AfterPacking };

bool peel_loops_completely(ManagedFunction& function, const ManagedModule& managed, const hir::Module& hir_module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           const ConstantObjects* objects, const BytePointers& byte_pointers,
                           const VectorWidthEntry* width,
                           ScalarPeelPhase phase, std::uint64_t growth_entry_threshold);

} // namespace cross::mir
